#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <SPI.h>
#include <nRF24L01.h>
#include <RF24.h>

// ===== Pin definitions (ESP32-S3) =====
#define CE_PIN    4
#define CSN_PIN   10
#define SCK_PIN   12
#define MOSI_PIN  11
#define MISO_PIN  13

// ===== Wi-Fi AP settings =====
static const char* AP_SSID = "ESP-32_Web_UI";
static const char* AP_PASS = "#$12345678$";

WebServer server(80);
RF24 radio(CE_PIN, CSN_PIN);

const uint8_t bleChannels[] = {2, 26, 80};
const uint8_t allChannels[] = {
  0, 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20,
  22, 24, 26, 28, 30, 32, 34, 36, 38, 40,
  42, 44, 46, 48, 50, 52, 54, 56, 58, 60,
  62, 64, 66, 68, 70, 72, 74, 76, 78, 80
};

int hopMode = 1;                  // 0 = BLE adv hopping, 1 = Full hopping
bool armedByCommand = false;      // Boot par FALSE: jab tak pehli command na aaye, RF IDLE
bool carrierActive = false;
bool radioReady = false;
uint8_t currentChannel = 45;
uint32_t hopCount = 0;
String lastSource = "NONE";       // NONE | WEB | SERIAL

static void applyCarrierState() {
  if (!radioReady || !armedByCommand) {
    carrierActive = false;
    return;
  }
  if (carrierActive) {
    radio.startConstCarrier(RF24_PA_MAX, currentChannel);
  } else {
    radio.stopConstCarrier();
  }
}

static bool initRadio(bool armAfterInit) {
  SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, CSN_PIN);
  delay(50);

  if (!radio.begin()) {
    radioReady = false;
    carrierActive = false;
    return false;
  }

  radioReady = true;
  radio.setPALevel(RF24_PA_MAX);
  radio.setDataRate(RF24_2MBPS);
  radio.setChannel(currentChannel);
  radio.setAutoAck(false);
  radio.setRetries(0, 0);
  radio.disableCRC();

  if (armAfterInit && armedByCommand) {
    carrierActive = true;
    applyCarrierState();
  } else {
    carrierActive = false;
    radio.stopConstCarrier();
  }
  return true;
}

static String statusJson() {
  bool connected = radioReady && radio.isChipConnected();
  String json = "{";
  json += "\"armed\":" + String(armedByCommand ? "true" : "false") + ",";
  json += "\"ready\":" + String(radioReady ? "true" : "false") + ",";
  json += "\"connected\":" + String(connected ? "true" : "false") + ",";
  json += "\"carrier\":" + String(carrierActive ? "true" : "false") + ",";
  json += "\"mode\":" + String(hopMode) + ",";
  json += "\"channel\":" + String(currentChannel) + ",";
  json += "\"hops\":" + String(hopCount) + ",";
  json += "\"source\":\"" + lastSource + "\"";
  json += "}";
  return json;
}

static void applyModeCommand(int v, const char* src) {
  hopMode = (v == 0) ? 0 : 1;
  armedByCommand = true;
  lastSource = src;
  if (radioReady) {
    carrierActive = true;
    applyCarrierState();
  }
}

static void applyToggleCommand(const char* src) {
  armedByCommand = true;
  lastSource = src;
  if (radioReady) {
    carrierActive = !carrierActive;
    applyCarrierState();
  }
}

static void applyReinitCommand(const char* src) {
  lastSource = src;
  initRadio(armedByCommand);
}

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>RF24 Carrier Lab</title>
  <style>
    :root{
      --bg:#0b0f14; --card:#121821; --card2:#18202c; --border:#243041;
      --text:#e6edf3; --muted:#8b9bb0; --accent:#22d3ee; --ok:#22c55e;
      --warn:#f59e0b; --err:#ef4444;
    }
    *{box-sizing:border-box;margin:0;padding:0}
    body{
      font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;
      background:radial-gradient(circle at top,#131d2a 0%,var(--bg) 55%);
      color:var(--text);min-height:100vh;padding:18px;
      display:flex;justify-content:center;align-items:flex-start;
    }
    .wrap{width:100%;max-width:480px;display:flex;flex-direction:column;gap:14px}
    .header{display:flex;justify-content:space-between;align-items:center;padding:4px 2px}
    .title h1{font-size:1.15rem;font-weight:700}
    .title p{font-size:.78rem;color:var(--muted);margin-top:2px}
    .pill{
      display:inline-flex;align-items:center;gap:6px;padding:6px 10px;
      border-radius:999px;font-size:.74rem;font-weight:600;
      background:var(--card);border:1px solid var(--border);
    }
    .dot{width:8px;height:8px;border-radius:50%;background:var(--err)}
    .dot.ok{background:var(--ok);box-shadow:0 0 8px var(--ok)}
    .dot.warn{background:var(--warn);box-shadow:0 0 8px var(--warn)}
    .card{background:var(--card);border:1px solid var(--border);border-radius:14px;padding:16px}
    .grid{display:grid;grid-template-columns:1fr 1fr;gap:10px}
    .stat{background:var(--card2);border:1px solid var(--border);border-radius:10px;padding:12px}
    .stat .label{font-size:.7rem;color:var(--muted);text-transform:uppercase;letter-spacing:.6px}
    .stat .val{font-size:1.25rem;font-weight:700;margin-top:4px;font-variant-numeric:tabular-nums}
    .stat .val.cyan{color:var(--accent)}
    .bar-wrap{margin-top:12px}
    .bar-head{display:flex;justify-content:space-between;font-size:.72rem;color:var(--muted);margin-bottom:6px}
    .bar{height:10px;background:#0a0e14;border-radius:999px;overflow:hidden;border:1px solid var(--border)}
    .bar-fill{height:100%;width:0%;border-radius:999px;background:linear-gradient(90deg,#06b6d4,#22d3ee,#38bdf8);transition:width .18s ease}
    .section-label{font-size:.72rem;color:var(--muted);text-transform:uppercase;letter-spacing:.7px;margin-bottom:10px;font-weight:600}
    .btn-row{display:grid;grid-template-columns:1fr 1fr;gap:10px}
    button{
      font-family:inherit;font-size:.86rem;font-weight:600;padding:12px;border-radius:10px;
      border:1px solid var(--border);background:var(--card2);color:var(--text);cursor:pointer;
    }
    button.active{background:rgba(34,211,238,.12);border-color:var(--accent);color:var(--accent)}
    button.primary{width:100%;margin-top:10px;padding:13px;font-size:.92rem;background:var(--ok);border-color:var(--ok);color:#06210f}
    button.primary.paused{background:var(--warn);border-color:var(--warn);color:#261602}
    button.secondary{width:100%;margin-top:8px;color:var(--muted);font-size:.82rem}
    .raw{font-family:ui-monospace,monospace;font-size:.72rem;color:var(--muted);background:#0a0e14;border:1px solid var(--border);border-radius:8px;padding:10px;margin-top:10px;overflow-x:auto;white-space:pre}
  </style>
</head>
<body>
  <div class="wrap">
    <div class="header">
      <div class="title">
        <h1>ESP32-S3 RF24 Lab</h1>
        <p>SoftAP: 192.168.4.1 &bull; Idle-Lock Enabled</p>
      </div>
      <div class="pill"><span id="connDot" class="dot"></span><span id="connText">Checking</span></div>
    </div>
    <div class="card">
      <div class="grid">
        <div class="stat"><div class="label">Current Channel</div><div class="val cyan" id="chVal">--</div></div>
        <div class="stat"><div class="label">Total Hops</div><div class="val" id="hopVal">0</div></div>
        <div class="stat"><div class="label">Carrier State</div><div class="val" id="carVal">IDLE</div></div>
        <div class="stat"><div class="label">Last Source</div><div class="val" id="srcVal">NONE</div></div>
      </div>
      <div class="bar-wrap">
        <div class="bar-head"><span>2400 MHz (CH 0)</span><span id="freqVal">-- MHz</span><span>2480 MHz (CH 80)</span></div>
        <div class="bar"><div class="bar-fill" id="chBar"></div></div>
      </div>
    </div>
    <div class="card">
      <div class="section-label">First Command Arms &amp; Selects Mode</div>
      <div class="btn-row">
        <button id="btnMode0" onclick="cmd('mode?v=0')">Mode 0 &bull; BLE</button>
        <button id="btnMode1" onclick="cmd('mode?v=1')">Mode 1 &bull; Full</button>
      </div>
      <button id="btnToggle" class="primary paused" onclick="cmd('toggle')">Arm / Toggle Carrier</button>
      <button class="secondary" onclick="cmd('reinit')">&#8635; Reinitialize nRF24L01+</button>
    </div>
    <div class="card" style="padding:12px 16px">
      <div class="section-label" style="margin-bottom:4px">Live Telemetry JSON</div>
      <div class="raw" id="raw">Waiting for /status...</div>
    </div>
  </div>
  <script>
    const el = id => document.getElementById(id);
    function updateUI(d) {
      const ok = d.ready && d.connected;
      el('connDot').className = 'dot ' + (ok ? 'ok' : (d.ready ? 'warn' : ''));
      el('connText').textContent = !d.armed ? 'IDLE LOCK' : (ok ? 'RF24 Ready' : 'No Link');
      el('chVal').textContent = 'CH ' + d.channel;
      el('freqVal').textContent = (2400 + d.channel) + ' MHz';
      el('hopVal').textContent = Number(d.hops).toLocaleString();
      el('carVal').textContent = !d.armed ? 'IDLE' : (d.carrier ? 'ON' : 'PAUSED');
      el('carVal').style.color = d.carrier ? '#22c55e' : '#f59e0b';
      el('srcVal').textContent = d.source || 'NONE';
      el('chBar').style.width = Math.max(0, Math.min(100, (d.channel / 80) * 100)) + '%';
      el('btnMode0').classList.toggle('active', d.armed && d.mode === 0);
      el('btnMode1').classList.toggle('active', d.armed && d.mode !== 0);
      const tBtn = el('btnToggle');
      tBtn.textContent = !d.armed ? 'Start Carrier (Arm)' : (d.carrier ? 'Pause Carrier' : 'Resume Carrier');
      tBtn.classList.toggle('paused', !d.carrier);
      el('raw').textContent = JSON.stringify(d, null, 2);
    }
    async function refresh() {
      try {
        const r = await fetch('/status', {cache:'no-store'});
        if (r.ok) updateUI(await r.json());
      } catch (e) {}
    }
    async function cmd(path) {
      try {
        const r = await fetch('/' + path, {cache:'no-store'});
        if (r.ok) updateUI(await r.json());
      } catch (e) {}
    }
    refresh();
    setInterval(refresh, 700);
  </script>
</body>
</html>
)rawliteral";

static void setupWebServer() {
  server.on("/", []() { server.send_P(200, "text/html", INDEX_HTML); });
  server.on("/status", []() { server.send(200, "application/json", statusJson()); });
  server.on("/mode", []() {
    int v = server.hasArg("v") ? server.arg("v").toInt() : 1;
    applyModeCommand(v, "WEB");
    server.send(200, "application/json", statusJson());
  });
  server.on("/toggle", []() {
    applyToggleCommand("WEB");
    server.send(200, "application/json", statusJson());
  });
  server.on("/reinit", []() {
    applyReinitCommand("WEB");
    server.send(200, "application/json", statusJson());
  });
  server.begin();
}

static void printHelp() {
  Serial.println("IDLE-LOCK ON. CMDs: 0=BLE | 1=Full | t=Toggle | r=Reinit | s=Status");
}

static void handleSerialCommand(char c) {
  if (c == '\r' || c == '\n') return;
  if (c == '0') {
    applyModeCommand(0, "SERIAL");
    Serial.println("ARMED [SERIAL] Mode -> 0 (BLE)");
  } else if (c == '1') {
    applyModeCommand(1, "SERIAL");
    Serial.println("ARMED [SERIAL] Mode -> 1 (Full)");
  } else if (c == 't' || c == 'T') {
    applyToggleCommand("SERIAL");
    Serial.printf("ARMED [SERIAL] Carrier -> %s\n", carrierActive ? "ON" : "PAUSED");
  } else if (c == 'r' || c == 'R') {
    applyReinitCommand("SERIAL");
    Serial.println(radioReady ? "RF24 reinitialized" : "RF24 init failed");
  } else if (c == 's' || c == 'S') {
    Serial.println(statusJson());
  } else {
    printHelp();
  }
}

void setup() {
  Serial.begin(115200);
  uint32_t waitStart = millis();
  while (!Serial && (millis() - waitStart < 3000)) delay(10);
  delay(300);

  Serial.println("\n=== ESP32-S3 + NRF24L01 Lab Controller | By: Yuvraj ===");

  WiFi.mode(WIFI_AP);
  bool apOk = WiFi.softAP(AP_SSID, AP_PASS);
  Serial.printf("AP %s: %s | IP: %s\n", AP_SSID, apOk ? "OK" : "FAIL", WiFi.softAPIP().toString().c_str());

  setupWebServer();

  if (initRadio(false)) {
    Serial.println("RF24 ready in IDLE LOCK (waiting for first command)");
  } else {
    Serial.println("RF24 not detected; AP & Serial still active");
  }
  printHelp();
}

void loop() {
  server.handleClient();

  while (Serial.available() > 0) {
    handleSerialCommand(static_cast<char>(Serial.read()));
  }

  static uint32_t lastHopUs = 0;
  static uint8_t hopIdx = 0;
  const uint16_t hopIntervalUs = 250;

  if (armedByCommand && radioReady && carrierActive && (micros() - lastHopUs >= hopIntervalUs)) {
    lastHopUs = micros();
    currentChannel = (hopMode == 0) ? bleChannels[hopIdx % 3] : allChannels[hopIdx % 41];
    hopIdx++;
    hopCount++;
    radio.setChannel(currentChannel);
  }
}
