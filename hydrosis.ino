#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <pgmspace.h>

// ---------- USER CONFIG ----------
const char* WIFI_SSID     = "JioFiber-Dutta home5G";
const char* WIFI_PASSWORD = "dutta#1234";

const bool USE_ANALOG = true; // true -> analog on A0; false -> digitalPin used
const int analogPin = A0;
const int digitalPin = D2; // if USE_ANALOG==false
const int alarmPin = D1;   // optional LED/buzzer

int THRESHOLD = 700; // initial threshold (0-1023) - tune during testing

// Sampling and history buffer
const unsigned long SAMPLE_INTERVAL = 800; // ms
const int HISTORY_SIZE = 120; // how many samples to keep

struct Sample {
  unsigned long t;
  int val;
  bool leak;
};

Sample historyBuf[HISTORY_SIZE];
int historyIndex = 0;

ESP8266WebServer server(80);

bool lastLeak = false;
unsigned long lastDebounceMs = 0;
const unsigned long DEBOUNCE_MS = 800;

// ------------- HTML PAGE (PROGMEM) -------------
// Use raw string literal to avoid escaping. Stored in flash.
const char MAIN_page[] PROGMEM = R"rawliteral(
<!doctype html>
<html>
<head>
  <meta charset="utf-8">
  <title>Hydrosys — Smart Leakage Detector</title>
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <style>
    body { font-family: Arial, sans-serif; margin:12px; background:#f7f9fc; color:#111; }
    .card { border-radius:10px; padding:14px; margin-bottom:14px; background:white; box-shadow:0 2px 8px rgba(0,0,0,0.06); }
    h2 { margin:0 0 8px 0; }
    .big { font-size:28px; font-weight:700; }
    .status-ok { color: #0b7a0b; }
    .status-alarm { color: #b71c1c; }
    #chart { display:flex; gap:3px; align-items:end; height:140px; padding:8px; border-radius:8px; border:1px dashed #e0e0e0; background:#fbfdff; overflow:hidden; }
    .bar { width:6px; background:#2196F3; opacity:0.95; border-radius:4px 4px 0 0; }
    .controls { display:flex; gap:10px; align-items:center; flex-wrap:wrap; }
    input[type=range] { width:220px; }
    button { padding:8px 12px; border-radius:8px; border:none; background:#1976d2; color:white; cursor:pointer; }
    .small { font-size:12px; color:#666; }
    .muted { color:#666; font-size:13px; }
    .meta { display:flex; gap:10px; align-items:center; margin-top:6px; }
  </style>
</head>
<body style = background-color: rgb(18, 8, 56)>
  <h2>Hydrosys — Smart Leakage Detector</h2>

  <div class="card">
    <div>Device: <strong>ESP Leak Node</strong></div>
    <div class="meta"><div>IP: <span id="ip">...</span></div><div class="muted">(open this IP on any device in same WiFi)</div></div>
    <div style="margin-top:8px;">
      <div id="leakText" class="big muted">Checking...</div>
      <div style="margin-top:6px;">Sensor value: <strong id="val">-</strong> &nbsp; Threshold: <strong id="thr">-</strong></div>
      <div class="small">Last update: <span id="last">-</span></div>
    </div>
  </div>

  <div class="card">
    <div style="display:flex; justify-content:space-between; align-items:center;">
      <div><strong>Recent readings</strong></div>
      <div class="controls">
        <label>Threshold: <span id="thrVal">-</span></label>
        <input id="thrRange" type="range" min="0" max="1023" step="1">
        <button id="btnSet">Set</button>
      </div>
    </div>
    <div id="chart" style="margin-top:10px;"></div>
    <div class="small" style="margin-top:8px;">This website is made by Prithwis Dutta (Team: GOATinnovators: Lead Dev.)</div>
  </div>

<script>
async function fetchStatus() {
  try {
    const r = await fetch('/status');
    if (!r.ok) return null;
    return await r.json();
  } catch(e) { console.error(e); return null; }
}

async function fetchHistory() {
  try {
    const r = await fetch('/history');
    if (!r.ok) return [];
    const j = await r.json();
    return j.samples || [];
  } catch(e) { return []; }
}

function updateUI(status) {
  if (!status) return;
  document.getElementById('val').textContent = status.value;
  document.getElementById('thr').textContent = status.threshold;
  document.getElementById('thrVal').textContent = status.threshold;
  document.getElementById('thrRange').value = status.threshold;
  const leak = status.leak;
  const el = document.getElementById('leakText');
  el.textContent = leak ? '⚠️ LEAK DETECTED' : 'All normal';
  el.className = leak ? 'status-alarm big' : 'status-ok big';
  document.getElementById('last').textContent = new Date(status.millis + Date.now() - (performance.timing.navigationStart || 0)).toLocaleTimeString();
}

function drawHistory(samples) {
  const container = document.getElementById('chart');
  container.innerHTML = '';
  if (samples.length === 0) {
    container.innerHTML = '<div style="color:#999;padding:12px">No data yet</div>';
    return;
  }
  // normalization
  let max = 1;
  samples.forEach(s => { if (s.val > max) max = s.val; });
  const lastN = samples.slice(-60);
  lastN.forEach(s => {
    const h = Math.max(3, Math.round((s.val / max) * 100));
    const div = document.createElement('div');
    div.className = 'bar';
    div.style.height = h + '%';
    if (s.leak) div.style.background = '#e53935';
    container.appendChild(div);
  });
}

async function refreshAll(){
  const s = await fetchStatus();
  updateUI(s);
  const hist = await fetchHistory();
  drawHistory(hist);
}

document.getElementById('btnSet').addEventListener('click', async ()=>{
  const v = document.getElementById('thrRange').value;
  try {
    await fetch('/setThreshold?value=' + v);
  } catch(e) { console.error(e); }
  await refreshAll();
});

// show host in IP area
document.getElementById('ip').textContent = window.location.host;

setInterval(refreshAll, 2000);
refreshAll();
</script>
</body>
</html>
)rawliteral";


void addHistory(int v, bool l) {
  historyBuf[historyIndex].t = millis();
  historyBuf[historyIndex].val = v;
  historyBuf[historyIndex].leak = l;
  historyIndex = (historyIndex + 1) % HISTORY_SIZE;
}

// Send webhook placeholder (not used in ESP-hosted-only mode). Keep for extension.
void sendWebhook(int value) {
  // empty for now - we are hosting site on ESP only
}

void handleRoot() {
  server.send_P(200, "text/html", MAIN_page);
}

void handleStatus() {
  int v;
  if (USE_ANALOG) {
    v = analogRead(analogPin);
  } else {
    int d = digitalRead(digitalPin);
    // assume active LOW for water contact modules - adjust as needed
    v = (d == LOW) ? 1023 : 0;
  }
  bool leak = USE_ANALOG ? (v <= THRESHOLD) : (digitalRead(digitalPin) == LOW);
  // build JSON manually
  String out = "{";
  out += "\"value\":" + String(v) + ",";
  out += "\"threshold\":" + String(THRESHOLD) + ",";
  out += "\"leak\":" + String(leak ? "true" : "false") + ",";
  out += "\"millis\":" + String(millis());
  out += "}";
  server.send(200, "application/json", out);
}

void handleHistory() {
  // Build JSON: {"samples":[{"t":..,"val":..,"leak":true}, ...]}
  String out = "{\"samples\":[";
  bool first = true;
  for (int i = 0; i < HISTORY_SIZE; ++i) {
    int idx = (historyIndex + i) % HISTORY_SIZE;
    if (historyBuf[idx].t == 0) continue;
    if (!first) out += ",";
    out += "{\"t\":" + String(historyBuf[idx].t) + ",";
    out += "\"val\":" + String(historyBuf[idx].val) + ",";
    out += "\"leak\":" + String(historyBuf[idx].leak ? "true" : "false") + "}";
    first = false;
  }
  out += "]}";
  server.send(200, "application/json", out);
}

void handleSetThreshold() {
  if (server.hasArg("value")) {
    int newt = server.arg("value").toInt();
    THRESHOLD = newt;
    String out = "{\"ok\":true, \"threshold\":" + String(THRESHOLD) + "}";
    server.send(200, "application/json", out);
  } else {
    server.send(400, "application/json", "{\"ok\":false, \"error\":\"no value\"}");
  }
}

void setupServerRoutes() {
  server.on("/", handleRoot);
  server.on("/status", handleStatus);
  server.on("/history", handleHistory);
  server.on("/setThreshold", handleSetThreshold);
  server.begin();
  Serial.println("HTTP server started");
}

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(alarmPin, OUTPUT);
  pinMode(D2, OUTPUT);
  pinMode(D3, OUTPUT);

  digitalWrite(D2, LOW);
  digitalWrite(D3, LOW);
  digitalWrite(alarmPin, LOW);

  if (!USE_ANALOG) {
    pinMode(digitalPin, INPUT_PULLUP); // adjust per module
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.printf("Connecting to %s ...\n", WIFI_SSID);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
    if (millis() - start > 20000) {
      Serial.println("\nCould not connect to WiFi. Restarting...");
      ESP.restart();
    }
  }
  Serial.println();
  Serial.print("Connected! IP: ");
  Serial.println(WiFi.localIP());

  setupServerRoutes();
}

unsigned long lastSampleMs = 0;

void loop() {
  server.handleClient();

  unsigned long now = millis();
  if (now - lastSampleMs >= SAMPLE_INTERVAL) {
    lastSampleMs = now;
    int rawVal = USE_ANALOG ? analogRead(analogPin) : (digitalRead(digitalPin) == LOW ? 1023 : 0);
    bool leak = USE_ANALOG ? (rawVal <= THRESHOLD) : (digitalRead(digitalPin) == LOW);

    // debounce: require DEBOUNCE_MS between state flips
    if (leak != lastLeak) {
      if (millis() - lastDebounceMs >= DEBOUNCE_MS) {
        lastDebounceMs = millis();
        lastLeak = leak;
        if (lastLeak) {
          Serial.println("Leak detected!");
          digitalWrite(alarmPin, HIGH);
          digitalWrite(D2, HIGH);
          digitalWrite(D3, HIGH);
          sendWebhook(rawVal); // placeholder
        } else {
          Serial.println("Leak stopped");
          digitalWrite(alarmPin, LOW);
          digitalWrite(D2, LOW);
          digitalWrite(D3, LOW);
        }
      }
    }

    addHistory(rawVal, leak);
    Serial.printf("val=%d leak=%d thr=%d\n", rawVal, leak ? 1 : 0, THRESHOLD);
  }
}
