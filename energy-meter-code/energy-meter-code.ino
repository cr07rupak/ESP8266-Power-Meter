#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <Adafruit_INA219.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <time.h>

/* ================= CONFIG ================= */
#define SD_CS D8
#define LOG_INTERVAL_MS 1000
#define STATE_SAVE_MS 5000

#define RELAY_PIN D0
#define BUZZER_PIN RX

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_ADDR 0x3C

const char* ssid = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

const long GMT_OFFSET_SEC = 19800;
const int  DST_OFFSET_SEC = 0;
/* ========================================== */

Adafruit_INA219 ina219;
ESP8266WebServer server(80);
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

/* -------- Measurements -------- */
float voltage=0, current=0, power=0;

/* -------- Energy -------- */
float ah_session=0, wh_session=0;
float ah_total=0, wh_total=0;

/* -------- Test control -------- */
float cutoffVoltage = 10.50;
bool testRunning = true;

/* -------- Timing -------- */
unsigned long lastSample=0, lastLog=0, lastSave=0, lastSaveMillis=0;
unsigned long lastOLED=0;

/* -------- Buzzer -------- */
unsigned long buzzerUntil=0;
bool buzzerActive=false;

/* -------- Status -------- */
bool sd_ok=false;

/* -------- File -------- */
String logFileName;

/* -------- OLED graph -------- */
#define PTS 40
float pbuf[PTS];
uint8_t pidx=0;

/* ================= WEB UI ================= */
const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Omega Energy Meter v2.2</title>
<style>
body{margin:0;background:#0f1115;color:#eaeaea;font-family:Arial}
.header{padding:14px;text-align:center;background:#15171c;font-size:20px}
.dashboard{padding:12px;display:grid;grid-template-columns:repeat(auto-fit,minmax(280px,1fr));gap:14px}
.box{background:#1c1f26;border-radius:12px;padding:14px}
.inner-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:12px}
.card{background:#232733;border-radius:10px;padding:12px}
.label{color:#9aa0a6;font-size:13px}
.value{font-size:22px;margin-top:4px}
button,input{background:#263238;color:#fff;border:0;padding:10px;border-radius:6px;width:100%}
canvas{width:100%;height:120px;background:#121417;border-radius:8px;margin-top:10px}
.status{display:flex;justify-content:space-between;font-size:12px;color:#9aa0a6;margin-top:10px}
.footer{text-align:center;color:#888;font-size:12px;padding:10px}

input[type=number]{box-sizing:border-box}
input[type=number]::-webkit-inner-spin-button,
input[type=number]::-webkit-outer-spin-button{-webkit-appearance:none;margin:0}
input[type=number]{-moz-appearance:textfield}
</style>
</head>

<body>
<div class="header">Omega Energy Meter v2.2</div>

<div class="dashboard">

<div class="box">
<div class="inner-grid">
<div class="card"><div class="label">Voltage</div><div class="value" id="v">--</div></div>
<div class="card"><div class="label">Current</div><div class="value" id="i">--</div></div>
<div class="card"><div class="label">Power</div><div class="value" id="p">--</div></div>
</div>
<canvas id="graph"></canvas>
<div class="status">
<div id="wifi">WiFi: --</div>
<div id="sd">SD: --</div>
<div id="ntp">NTP: --</div>
</div>
</div>

<div class="box">
<div class="inner-grid">
<div class="card"><div class="label">Session Ah</div><div class="value" id="ah_s">--</div></div>
<div class="card"><div class="label">Session Wh</div><div class="value" id="wh_s">--</div></div>
</div>
</div>

<div class="box">
<div class="inner-grid">
<div class="card"><div class="label">Total Ah</div><div class="value" id="ah_t">--</div></div>
<div class="card"><div class="label">Total Wh</div><div class="value" id="wh_t">--</div></div>
</div>
</div>

<div class="box">
<div class="label">Cutoff Voltage (V)</div>
<input id="cut" type="number" step="0.01" value="10.50">
<button style="margin-top:8px" onclick="fetch('/set_cutoff?v='+cut.value)">Update</button>
</div>

<div class="box">
<button onclick="location='/download'">Download CSV</button>
</div>

</div>

<div class="footer" id="save">Last save: --</div>

<script>
const canvas=document.getElementById("graph");
const ctx=canvas.getContext("2d");
let data=[],MAX=60;

function draw(val){
 data.push(val); if(data.length>MAX) data.shift();
 ctx.clearRect(0,0,canvas.width,canvas.height);
 let m=Math.max(...data,1);
 ctx.beginPath();
 data.forEach((v,i)=>{
  let x=i/(MAX-1)*canvas.width;
  let y=canvas.height-(v/m)*canvas.height;
  i?ctx.lineTo(x,y):ctx.moveTo(x,y);
 });
 ctx.strokeStyle="#00e5ff"; ctx.stroke();
}

function upd(){
 fetch('/data').then(r=>r.json()).then(d=>{
  v.textContent=d.v.toFixed(2)+" V";
  i.textContent=d.i.toFixed(3)+" A";
  p.textContent=d.p.toFixed(2)+" W";
  ah_s.textContent=d.ah_s.toFixed(4);
  wh_s.textContent=d.wh_s.toFixed(4);
  ah_t.textContent=d.ah_t.toFixed(4);
  wh_t.textContent=d.wh_t.toFixed(4);
  wifi.textContent="WiFi: "+(d.wifi?"OK":"NO");
  sd.textContent="SD: "+(d.sd?"OK":"NO");
  ntp.textContent="NTP: "+(d.ntp?"OK":"NO");
  save.textContent="Last save: "+d.save_age+" s ago";
  draw(d.p);
 });
}
setInterval(upd,1000); upd();
</script>
</body>
</html>
)rawliteral";

/* ================= HELPERS ================= */

void beep(unsigned long ms){
  digitalWrite(BUZZER_PIN,HIGH);
  buzzerUntil=millis()+ms;
  buzzerActive=true;
}

void buzzerTask(){
  if(buzzerActive && millis()>buzzerUntil){
    digitalWrite(BUZZER_PIN,LOW);
    buzzerActive=false;
  }
}

void oledStartup(){
  display.clearDisplay();
  display.setTextSize(2);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0,0);
  display.println("OMEGA");
  display.setTextSize(1);
  display.println("Battery Tester");
  display.println("Initializing...");
  display.display();
  delay(1200);
}

void updateOLED(){
  if(millis()-lastOLED<500) return;
  lastOLED=millis();

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  if(testRunning){
    display.setTextSize(1);
    display.setCursor(0,0);
    display.println("DISCHARGING");

    display.setTextSize(2);
    display.setCursor(0,10);
    display.print(voltage,2); display.println("V");

    display.setTextSize(1);
    display.setCursor(0,32);
    display.printf("%.3fA  %.1fW",current,power);

    float maxp=1;
    for(int i=0;i<PTS;i++) maxp=max(maxp,pbuf[i]);

    for(int i=1;i<PTS;i++){
      int x1=i-1, x2=i;
      int y1=63-(pbuf[(pidx+i-1)%PTS]/maxp)*20;
      int y2=63-(pbuf[(pidx+i)%PTS]/maxp)*20;
      display.drawLine(x1*3,y1,x2*3,y2,SSD1306_WHITE);
    }

    display.setCursor(0,54);
    display.printf("Ah %.3f  Cut %.2f",ah_session,cutoffVoltage);
  } else {
    display.setTextSize(1);
    display.setCursor(0,0);
    display.println("TEST COMPLETE");
    display.setCursor(0,14);
    display.printf("V: %.2f",voltage);
    display.setCursor(0,24);
    display.printf("Ah: %.3f",ah_session);
    display.setCursor(0,34);
    display.printf("Wh: %.2f",wh_session);
    display.setCursor(0,46);
    display.println("Relay OFF");
  }
  display.display();
}

String dateString(){
  time_t now=time(nullptr);
  struct tm* t=localtime(&now);
  char b[16];
  sprintf(b,"%04d-%02d-%02d",t->tm_year+1900,t->tm_mon+1,t->tm_mday);
  return String(b);
}

String dateTimeIST(){
  time_t now=time(nullptr);
  if(now<100000) return "NA";
  struct tm* t=localtime(&now);
  char buf[20];
  sprintf(buf,"%04d-%02d-%02d %02d:%02d:%02d",
          t->tm_year+1900,t->tm_mon+1,t->tm_mday,
          t->tm_hour,t->tm_min,t->tm_sec);
  return String(buf);
}

/* ================= WEB ================= */

void handleData(){
  String j="{";
  j+="\"v\":"+String(voltage)+",";
  j+="\"i\":"+String(current)+",";
  j+="\"p\":"+String(power)+",";
  j+="\"ah_s\":"+String(ah_session)+",";
  j+="\"wh_s\":"+String(wh_session)+",";
  j+="\"ah_t\":"+String(ah_total)+",";
  j+="\"wh_t\":"+String(wh_total)+",";
  j+="\"wifi\":"+(WiFi.status()==WL_CONNECTED?String("true"):String("false"))+",";
  j+="\"sd\":"+(sd_ok?String("true"):String("false"))+",";
  j+="\"ntp\":"+(time(nullptr)>100000?String("true"):String("false"))+",";
  j+="\"save_age\":"+String((millis()-lastSaveMillis)/1000);
  j+="}";
  server.send(200,"application/json",j);
}

void handleSetCutoff(){
  if(server.hasArg("v")) cutoffVoltage=server.arg("v").toFloat();
  server.send(200,"text/plain","OK");
}

void handleDownload(){
  File f=SD.open(logFileName,FILE_READ);
  if(!f){server.send(404,"text/plain","No file");return;}
  server.streamFile(f,"text/csv");
  f.close();
}

/* ================= SETUP ================= */

void setup(){
  Serial.begin(115200);
  Wire.begin(D2,D1);
  ina219.begin();

  display.begin(SSD1306_SWITCHCAPVCC,OLED_ADDR);
  oledStartup();

  pinMode(RELAY_PIN,OUTPUT);
  pinMode(BUZZER_PIN,OUTPUT);
  digitalWrite(RELAY_PIN,HIGH);

  WiFi.begin(ssid,password);
  while(WiFi.status()!=WL_CONNECTED) delay(300);

  configTime(GMT_OFFSET_SEC,DST_OFFSET_SEC,"time.google.com");

  sd_ok=SD.begin(SD_CS);

  logFileName="/log_"+dateString()+".csv";
  if(sd_ok && !SD.exists(logFileName)){
    File f=SD.open(logFileName,FILE_WRITE);
    f.println("uptime,datetime,voltage,current,power,Ah,Wh");
    f.close();
  }

  server.on("/",[](){server.send_P(200,"text/html",PAGE);});
  server.on("/data",handleData);
  server.on("/set_cutoff",handleSetCutoff);
  server.on("/download",handleDownload);
  server.begin();

  beep(150);
  lastSample=millis();
  lastSaveMillis=millis();
}

/* ================= LOOP ================= */

void loop(){
  server.handleClient();
  buzzerTask();
  updateOLED();

  unsigned long now=millis();

  if(testRunning && now-lastLog>=LOG_INTERVAL_MS){
    lastLog=now;

    voltage=ina219.getBusVoltage_V();
    current=ina219.getCurrent_mA()/1000.0;
    power=voltage*current;

    pbuf[pidx++]=power; if(pidx>=PTS) pidx=0;

    float dt=(now-lastSample)/3600000.0;
    lastSample=now;

    ah_session+=current*dt;
    wh_session+=power*dt;
    ah_total+=current*dt;
    wh_total+=power*dt;

    if(sd_ok){
      File f=SD.open(logFileName,FILE_WRITE);
      if(f){
        f.printf("%lu,%s,%.3f,%.4f,%.3f,%.6f,%.6f\n",
          now/1000,dateTimeIST().c_str(),
          voltage,current,power,
          ah_total,wh_total);
        f.close();
      }
    }

    if(voltage<=cutoffVoltage){
      testRunning=false;
      digitalWrite(RELAY_PIN,LOW);
      beep(800);
    }
  }

  if(sd_ok && now-lastSave>=STATE_SAVE_MS){
    lastSave=now;
    lastSaveMillis=millis();
  }
}
