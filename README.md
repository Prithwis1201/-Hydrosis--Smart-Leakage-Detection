# -Hydrosis--Smart-Leakage-Detection
This is the code for our Viksit Bharat Builathon 2025, 
This is a smart leakage detection system which can detect leaks from a pipeline and push the data and the alerts
to the website.

plug in 2 LEDs, and a buzzer to Pins: D1, D2, and D3 respectively of ESP8266 microcontroller.
connect a water sensor to A0 pin of the ESP8266.
Update the ssid and the pass. of the wifi near you in the code and let the ESP connect. after connecting, it will print the ip address in the
serial monitor (use baud rate as 115200).
Just type in the ip address in your browser and make sure your device is connected to the same wifi to access the website.

You can modify the sensor threshold directly from the website. The website will also show the graph of the values detected.

To use the code, just paste it in Arduino IDE and install the required libraries, before that you must install the CH340 driver.
