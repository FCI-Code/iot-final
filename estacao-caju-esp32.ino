// =====================================================================
//  ESTAÇÃO DE MONITORAMENTO DE CAJUEIROS — ESP32
//  Projeto Monitores PID IoT 2026
//
//  Baseada na estação meteorológica do repositório (DHT11, BMP180,
//  MQ-135 e sensor de chuva) e estendida para o cultivo de caju:
//    - umidade do solo (sensor capacitivo) e luminosidade (LDR)
//    - irrigação automática com relé (bloqueada durante chuva)
//    - déficit de pressão de vapor (DPV) e estimativa de molhamento foliar
//    - risco indicativo de antracnose e oídio
//    - integração via MQTT/JSON com outros sistemas (dashboard,
//      Node-RED, backend), recebendo comandos e configurações remotas
//
//  Bibliotecas (Gerenciador de Bibliotecas da Arduino IDE):
//    - DHT sensor library (Adafruit) + Adafruit Unified Sensor
//    - SFE_BMP180 (zip, como no README do repositório)
//    - PubSubClient (Nick O'Leary)
//    - ArduinoJson (Benoit Blanchon) v7
//  Placa: "ESP32 Dev Module" (pacote esp32 da Espressif)
// =====================================================================

#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <Wire.h>
#include <DHT.h>
#include <SFE_BMP180.h>
#include <time.h>
#include <math.h>

#include "config.h"

// ---------------------------------------------------------------------
//  Intervalos internos
// ---------------------------------------------------------------------
const unsigned long INTERVALO_LEITURA_MS     = 5000;   // amostragem dos sensores
const unsigned long INTERVALO_RECONEXAO_MS   = 5000;   // tentativa de reconectar MQTT
const unsigned long DEBOUNCE_CHUVA_MS        = 2000;   // chuva precisa ficar estável
const unsigned long COOLDOWN_ALERTA_MS       = 3600000UL; // repete o mesmo alerta no máx. 1x/h

// ---------------------------------------------------------------------
//  Objetos
// ---------------------------------------------------------------------
DHT dht(PINO_DHT, TIPO_DHT);
SFE_BMP180 bmp;
WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
Preferences prefs;

// ---------------------------------------------------------------------
//  Estado
// ---------------------------------------------------------------------
struct Leituras {
  float  tempAr     = NAN;   // °C (DHT11)
  float  umidAr     = NAN;   // %  (DHT11)
  float  dpv        = NAN;   // kPa
  double tempBmp    = NAN;   // °C (BMP180)
  double pressaoAbs = NAN;   // hPa
  double pressaoMar = NAN;   // hPa
  float  ppm        = NAN;   // MQ-135
  int    soloBruto  = 0;
  float  soloPct    = NAN;   // %
  float  luzPct     = NAN;   // %
  bool   chovendo   = false;
} L;

struct Configuracao {
  uint32_t intervaloTelemetriaS;
  float    limiarSoloSeco;
  float    limiarSoloAlvo;
  uint32_t duracaoMaxIrrigacaoS;
  uint32_t intervaloMinIrrigacaoS;
  bool     modoAuto;
  int      soloBrutoSeco;
  int      soloBrutoUmido;
} cfg;

// Irrigação
bool          irrigando          = false;
bool          irrigacaoManual    = false;
bool          jaIrrigou          = false;
unsigned long inicioIrrigacao    = 0;
unsigned long fimUltimaIrrigacao = 0;
uint32_t      duracaoIrrigacaoS  = 0;

// Fitossanidade
unsigned long molhamentoMs = 0;            // período contínuo de folha molhada
String riscoAntracnose = "baixo";
String riscoOidio      = "baixo";

// Sensores
bool bmpOk = false;

// Temporizadores
unsigned long ultimaLeitura      = 0;
unsigned long ultimaTelemetria   = 0;
unsigned long ultimaReconexao    = 0;

// Buzzer não bloqueante
int           bipesRestantes = 0;
bool          buzzerLigado   = false;
unsigned long buzzerMarca    = 0;

// Controle de repetição de alertas
struct ControleAlerta { const char* tipo; unsigned long ultimo; bool ativo; };
ControleAlerta alertas[] = {
  {"solo_seco", 0, false},
  {"estresse_calor", 0, false},
  {"ar_seco", 0, false},
  {"risco_antracnose_alto", 0, false},
  {"falha_sensor", 0, false},
};

// Tópicos MQTT
String idDispositivo;
String tTelemetria, tAlertas, tStatus, tComando, tResposta, tConfig;

// =====================================================================
//  Utilidades
// =====================================================================
float arred(float v, int casas = 1) {
  float f = powf(10, casas);
  return roundf(v * f) / f;
}

// Coloca o número no JSON ou null se a leitura for inválida
void numJson(JsonObject obj, const char* chave, double valor, int casas = 1) {
  if (isnan(valor)) obj[chave] = nullptr;
  else obj[chave] = arred((float)valor, casas);
}

uint32_t mediaMilliVolts(int pino, int amostras = 10) {
  uint32_t soma = 0;
  for (int i = 0; i < amostras; i++) soma += analogReadMilliVolts(pino);
  return soma / amostras;
}

int mediaBruta(int pino, int amostras = 10) {
  long soma = 0;
  for (int i = 0; i < amostras; i++) soma += analogRead(pino);
  return soma / amostras;
}

String horarioIso() {
  time_t agora = time(nullptr);
  if (agora < 1700000000) return "";        // NTP ainda não sincronizou
  struct tm t;
  localtime_r(&agora, &t);
  char buf[32];
  strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S-03:00", &t);
  return String(buf);
}

void definirRele(bool ligar) {
  bool nivel = RELE_ATIVO_EM_LOW ? !ligar : ligar;
  digitalWrite(PINO_RELE, nivel ? HIGH : LOW);
}

void bipar(int vezes) {
  bipesRestantes = vezes;
  buzzerLigado = false;
  buzzerMarca = 0;
}

void atualizarBuzzer() {
  if (bipesRestantes <= 0) return;
  unsigned long agora = millis();
  if (!buzzerLigado && agora - buzzerMarca >= 200) {
    tone(PINO_BUZZER, 1500);
    buzzerLigado = true;
    buzzerMarca = agora;
  } else if (buzzerLigado && agora - buzzerMarca >= 300) {
    noTone(PINO_BUZZER);
    buzzerLigado = false;
    buzzerMarca = agora;
    bipesRestantes--;
  }
}

// =====================================================================
//  Configuração persistente (flash)
// =====================================================================
void carregarConfiguracao() {
  prefs.begin("caju", true);
  cfg.intervaloTelemetriaS   = prefs.getUInt("intTel",  PADRAO_INTERVALO_TELEMETRIA_S);
  cfg.limiarSoloSeco         = prefs.getFloat("solSeco", PADRAO_LIMIAR_SOLO_SECO);
  cfg.limiarSoloAlvo         = prefs.getFloat("solAlvo", PADRAO_LIMIAR_SOLO_ALVO);
  cfg.duracaoMaxIrrigacaoS   = prefs.getUInt("durIrr",  PADRAO_DURACAO_MAX_IRRIGACAO_S);
  cfg.intervaloMinIrrigacaoS = prefs.getUInt("intIrr",  PADRAO_INTERVALO_MIN_IRRIGACAO_S);
  cfg.modoAuto               = prefs.getBool("auto",    PADRAO_MODO_AUTO);
  cfg.soloBrutoSeco          = prefs.getInt("brSeco",   PADRAO_SOLO_BRUTO_SECO);
  cfg.soloBrutoUmido         = prefs.getInt("brUmido",  PADRAO_SOLO_BRUTO_UMIDO);
  prefs.end();
}

void salvarConfiguracao() {
  prefs.begin("caju", false);
  prefs.putUInt("intTel",   cfg.intervaloTelemetriaS);
  prefs.putFloat("solSeco", cfg.limiarSoloSeco);
  prefs.putFloat("solAlvo", cfg.limiarSoloAlvo);
  prefs.putUInt("durIrr",   cfg.duracaoMaxIrrigacaoS);
  prefs.putUInt("intIrr",   cfg.intervaloMinIrrigacaoS);
  prefs.putBool("auto",     cfg.modoAuto);
  prefs.putInt("brSeco",    cfg.soloBrutoSeco);
  prefs.putInt("brUmido",   cfg.soloBrutoUmido);
  prefs.end();
}

// =====================================================================
//  Publicação MQTT
// =====================================================================
bool publicarJson(const String& topico, JsonDocument& doc, bool retido = false) {
  if (!mqtt.connected()) return false;
  char buf[1024];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  return mqtt.publish(topico.c_str(), (const uint8_t*)buf, n, retido);
}

void publicarAlerta(const char* tipo, const char* nivel, const String& mensagem) {
  Serial.printf("[ALERTA] %s (%s): %s\n", tipo, nivel, mensagem.c_str());
  JsonDocument doc;
  doc["dispositivo"] = idDispositivo;
  doc["ts"] = horarioIso();
  doc["tipo"] = tipo;
  doc["nivel"] = nivel;          // info | aviso | critico
  doc["mensagem"] = mensagem;
  publicarJson(tAlertas, doc);
}

// Alerta de condição contínua: dispara ao entrar na condição e repete no
// máximo a cada COOLDOWN_ALERTA_MS enquanto ela persistir.
void verificarAlerta(const char* tipo, bool condicao, const char* nivel, const String& msg) {
  for (auto& a : alertas) {
    if (strcmp(a.tipo, tipo) != 0) continue;
    unsigned long agora = millis();
    if (condicao) {
      if (!a.ativo || agora - a.ultimo >= COOLDOWN_ALERTA_MS) {
        publicarAlerta(tipo, nivel, msg);
        a.ultimo = agora;
      }
      a.ativo = true;
    } else {
      a.ativo = false;
    }
    return;
  }
}

void publicarConfiguracao() {
  JsonDocument doc;
  doc["intervalo_telemetria_s"]    = cfg.intervaloTelemetriaS;
  doc["limiar_solo_seco"]          = cfg.limiarSoloSeco;
  doc["limiar_solo_alvo"]          = cfg.limiarSoloAlvo;
  doc["duracao_max_irrigacao_s"]   = cfg.duracaoMaxIrrigacaoS;
  doc["intervalo_min_irrigacao_s"] = cfg.intervaloMinIrrigacaoS;
  doc["modo_auto"]                 = cfg.modoAuto;
  doc["solo_bruto_seco"]           = cfg.soloBrutoSeco;
  doc["solo_bruto_umido"]          = cfg.soloBrutoUmido;
  publicarJson(tConfig, doc, true);
}

void publicarResposta(const char* acao, bool ok, const String& detalhe) {
  JsonDocument doc;
  doc["acao"] = acao;
  doc["ok"] = ok;
  doc["detalhe"] = detalhe;
  doc["ts"] = horarioIso();
  publicarJson(tResposta, doc);
}

void publicarTelemetria() {
  JsonDocument doc;
  doc["dispositivo"] = idDispositivo;
  doc["ts"] = horarioIso();
  doc["uptime_s"] = millis() / 1000;

  JsonObject ar = doc["ar"].to<JsonObject>();
  numJson(ar, "temperatura_c", L.tempAr);
  numJson(ar, "umidade_pct", L.umidAr);
  numJson(ar, "dpv_kpa", L.dpv, 2);
  numJson(ar, "qualidade_ppm", L.ppm);

  JsonObject pr = doc["pressao"].to<JsonObject>();
  numJson(pr, "absoluta_hpa", L.pressaoAbs);
  numJson(pr, "nivel_mar_hpa", L.pressaoMar);
  numJson(pr, "temperatura_bmp_c", L.tempBmp);

  JsonObject solo = doc["solo"].to<JsonObject>();
  numJson(solo, "umidade_pct", L.soloPct);
  solo["bruto"] = L.soloBruto;

  numJson(doc.as<JsonObject>(), "luz_pct", L.luzPct, 0);
  doc["chuva"] = L.chovendo;

  JsonObject irr = doc["irrigacao"].to<JsonObject>();
  irr["ativa"] = irrigando;
  irr["modo"] = cfg.modoAuto ? "auto" : "manual";
  if (irrigando) irr["origem"] = irrigacaoManual ? "comando" : "auto";
  if (irrigando) {
    uint32_t passou = (millis() - inicioIrrigacao) / 1000;
    irr["restante_s"] = passou < duracaoIrrigacaoS ? duracaoIrrigacaoS - passou : 0;
  }

  JsonObject fito = doc["fitossanidade"].to<JsonObject>();
  fito["molhamento_h"] = arred(molhamentoMs / 3600000.0f, 1);
  fito["risco_antracnose"] = riscoAntracnose;
  fito["risco_oidio"] = riscoOidio;

  doc["rssi"] = WiFi.RSSI();

  if (publicarJson(tTelemetria, doc)) Serial.println("[MQTT] Telemetria publicada.");
}

// =====================================================================
//  Leitura dos sensores
// =====================================================================
void lerDHT() {
  float u = dht.readHumidity();
  float t = dht.readTemperature();
  L.umidAr = u;
  L.tempAr = t;
  if (!isnan(u) && !isnan(t)) {
    // Déficit de pressão de vapor (Tetens)
    float es = 0.6108f * expf(17.27f * t / (t + 237.3f));
    L.dpv = es * (1.0f - u / 100.0f);
  } else {
    L.dpv = NAN;
  }
}

void lerPressao() {
  if (!bmpOk) return;
  double t, p;
  char s = bmp.startTemperature();
  if (s == 0) { L.pressaoAbs = NAN; return; }
  delay(s);
  if (bmp.getTemperature(t) == 0) { L.pressaoAbs = NAN; return; }
  s = bmp.startPressure(3);
  if (s == 0) { L.pressaoAbs = NAN; return; }
  delay(s);
  if (bmp.getPressure(p, t) == 0) { L.pressaoAbs = NAN; return; }
  L.tempBmp = t;
  L.pressaoAbs = p;
  L.pressaoMar = bmp.sealevel(p, ALTITUDE_M);
}

void lerQualidadeAr() {
  // Tensão real na saída do módulo (desfazendo o divisor)
  float vout = (mediaMilliVolts(PINO_MQ135) / 1000.0f) * MQ135_FATOR_DIVISOR;
  if (vout < 0.05f) { L.ppm = NAN; return; }
  float rs = MQ135_RL * (MQ135_VCC - vout) / vout;
  float razao = rs / MQ135_R0;
  float ppmLog = (log10f(razao) - MQ135_B) / MQ135_M;
  L.ppm = powf(10, ppmLog);
}

void lerSolo() {
  int bruto = mediaBruta(PINO_SOLO);
  L.soloBruto = bruto;
  // Leituras nos extremos indicam sensor desconectado ou em curto
  if (bruto <= 10 || bruto >= 4090 || cfg.soloBrutoSeco == cfg.soloBrutoUmido) {
    L.soloPct = NAN;
    return;
  }
  // Sensor capacitivo: quanto mais úmido, MENOR a leitura
  float pct = 100.0f * (cfg.soloBrutoSeco - bruto) / (float)(cfg.soloBrutoSeco - cfg.soloBrutoUmido);
  L.soloPct = constrain(pct, 0.0f, 100.0f);
}

void lerLuz() {
  // LDR ligado ao 3V3 e resistor de 10k ao GND: mais luz = mais tensão
  L.luzPct = 100.0f * mediaBruta(PINO_LDR) / 4095.0f;
}

// =====================================================================
//  Irrigação
// =====================================================================
void iniciarIrrigacao(uint32_t duracaoS, bool manual) {
  if (L.chovendo) {
    publicarResposta("irrigar", false, "chuva detectada");
    return;
  }
  if (duracaoS > cfg.duracaoMaxIrrigacaoS) duracaoS = cfg.duracaoMaxIrrigacaoS;
  if (duracaoS == 0) return;
  irrigando = true;
  irrigacaoManual = manual;
  duracaoIrrigacaoS = duracaoS;
  inicioIrrigacao = millis();
  definirRele(true);
  Serial.printf("[IRRIGACAO] Iniciada (%s) por %lu s\n", manual ? "manual" : "auto", (unsigned long)duracaoS);
  publicarAlerta("irrigacao_inicio", "info",
                 String("Irrigacao ") + (manual ? "manual" : "automatica") +
                 " por " + duracaoS + " s (solo " +
                 (isnan(L.soloPct) ? String("?") : String(L.soloPct, 0)) + "%)");
}

void pararIrrigacao(const char* motivo) {
  if (!irrigando) return;
  definirRele(false);
  irrigando = false;
  jaIrrigou = true;
  fimUltimaIrrigacao = millis();
  unsigned long durou = (millis() - inicioIrrigacao) / 1000;
  Serial.printf("[IRRIGACAO] Parada: %s (%lu s)\n", motivo, durou);
  publicarAlerta("irrigacao_fim", "info", String("Irrigacao encerrada: ") + motivo + " apos " + durou + " s");
}

void controlarIrrigacao() {
  unsigned long agora = millis();

  if (irrigando) {
    if (agora - inicioIrrigacao >= duracaoIrrigacaoS * 1000UL) {
      pararIrrigacao("tempo");
    } else if (!irrigacaoManual && !isnan(L.soloPct) && L.soloPct >= cfg.limiarSoloAlvo) {
      pararIrrigacao("solo_umido");
    } else if (!irrigacaoManual && isnan(L.soloPct)) {
      pararIrrigacao("falha_sensor_solo");
    }
    return;
  }

  if (!cfg.modoAuto || L.chovendo || isnan(L.soloPct)) return;
  bool descansou = !jaIrrigou || agora - fimUltimaIrrigacao >= cfg.intervaloMinIrrigacaoS * 1000UL;
  if (L.soloPct < cfg.limiarSoloSeco && descansou) {
    iniciarIrrigacao(cfg.duracaoMaxIrrigacaoS, false);
  }
}

// =====================================================================
//  Chuva (verificada continuamente, com debounce)
// =====================================================================
void atualizarChuva() {
  static bool ultimoBruto = false;
  static unsigned long desde = 0;
  bool bruto = digitalRead(PINO_CHUVA) == LOW;
  if (bruto != ultimoBruto) { ultimoBruto = bruto; desde = millis(); }
  if (bruto == L.chovendo || millis() - desde < DEBOUNCE_CHUVA_MS) return;

  L.chovendo = bruto;
  digitalWrite(PINO_LED_CHUVA, L.chovendo ? HIGH : LOW);
  if (L.chovendo) {
    bipar(3);
    publicarAlerta("chuva_inicio", "aviso", "Chuva detectada");
    pararIrrigacao("chuva");
  } else {
    publicarAlerta("chuva_fim", "info", "Chuva cessou");
  }
}

// =====================================================================
//  Agronomia do cajueiro (valores indicativos — ajuste com o agrônomo)
// =====================================================================
void avaliarCultura() {
  // Molhamento foliar estimado: UR muito alta ou chuva
  bool molhado = L.chovendo || (!isnan(L.umidAr) && L.umidAr >= 90);
  if (molhado) molhamentoMs += INTERVALO_LEITURA_MS;
  else molhamentoMs = 0;

  float t = L.tempAr, ur = L.umidAr;
  bool tempValida = !isnan(t) && !isnan(ur);

  // Antracnose (Colletotrichum): favorecida por chuva/UR alta e 22–32 °C,
  // crítica na floração e frutificação.
  String antracnose = "baixo";
  if (tempValida && t >= 22 && t <= 32) {
    if (molhamentoMs >= 6UL * 3600000UL) antracnose = "alto";
    else if (ur >= 85 || L.chovendo) antracnose = "moderado";
  }
  riscoAntracnose = antracnose;

  // Oídio: favorecido por UR elevada SEM chuva e temperaturas amenas.
  String oidio = "baixo";
  if (tempValida && !L.chovendo && ur >= 70 && t >= 18 && t <= 28) {
    oidio = (ur >= 80) ? "alto" : "moderado";
  }
  riscoOidio = oidio;

  verificarAlerta("risco_antracnose_alto", riscoAntracnose == "alto", "aviso",
                  "Folhas molhadas por mais de 6 h com temperatura favoravel a antracnose");
  verificarAlerta("estresse_calor", tempValida && t >= 38, "aviso",
                  String("Temperatura do ar em ") + String(t, 1) + " C");
  verificarAlerta("ar_seco", tempValida && ur < 30, "aviso",
                  String("Umidade relativa em ") + String(ur, 0) + "%");
  verificarAlerta("solo_seco", !isnan(L.soloPct) && L.soloPct < cfg.limiarSoloSeco,
                  "aviso", String("Umidade do solo em ") + String(L.soloPct, 0) + "%");
  verificarAlerta("falha_sensor", !tempValida || isnan(L.soloPct) || !bmpOk, "critico",
                  String("Falha: ") + (tempValida ? "" : "DHT11 ") +
                  (isnan(L.soloPct) ? "solo " : "") + (bmpOk ? "" : "BMP180"));
}

// =====================================================================
//  Comandos recebidos via MQTT
// =====================================================================
void aoReceberMensagem(char* topico, byte* payload, unsigned int tamanho) {
  JsonDocument doc;
  DeserializationError erro = deserializeJson(doc, payload, tamanho);
  if (erro) {
    publicarResposta("?", false, String("JSON invalido: ") + erro.c_str());
    return;
  }
  const char* acao = doc["acao"] | "";
  Serial.printf("[MQTT] Comando recebido: %s\n", acao);

  if (strcmp(acao, "irrigar") == 0) {
    uint32_t dur = doc["duracao_s"] | cfg.duracaoMaxIrrigacaoS;
    if (irrigando) { publicarResposta(acao, false, "ja esta irrigando"); return; }
    iniciarIrrigacao(dur, true);
    if (irrigando) publicarResposta(acao, true, String("irrigando por ") + duracaoIrrigacaoS + " s");

  } else if (strcmp(acao, "parar_irrigacao") == 0) {
    pararIrrigacao("comando remoto");
    publicarResposta(acao, true, "irrigacao parada");

  } else if (strcmp(acao, "config") == 0) {
    if (doc["intervalo_telemetria_s"].is<uint32_t>()) {
      uint32_t v = doc["intervalo_telemetria_s"];
      cfg.intervaloTelemetriaS = v < 5 ? 5 : v;
    }
    if (doc["limiar_solo_seco"].is<float>())             cfg.limiarSoloSeco         = doc["limiar_solo_seco"];
    if (doc["limiar_solo_alvo"].is<float>())             cfg.limiarSoloAlvo         = doc["limiar_solo_alvo"];
    if (doc["duracao_max_irrigacao_s"].is<uint32_t>())   cfg.duracaoMaxIrrigacaoS   = doc["duracao_max_irrigacao_s"];
    if (doc["intervalo_min_irrigacao_s"].is<uint32_t>()) cfg.intervaloMinIrrigacaoS = doc["intervalo_min_irrigacao_s"];
    if (doc["modo_auto"].is<bool>())                     cfg.modoAuto               = doc["modo_auto"];
    if (doc["solo_bruto_seco"].is<int>())                cfg.soloBrutoSeco          = doc["solo_bruto_seco"];
    if (doc["solo_bruto_umido"].is<int>())               cfg.soloBrutoUmido         = doc["solo_bruto_umido"];
    if (cfg.limiarSoloAlvo <= cfg.limiarSoloSeco) cfg.limiarSoloAlvo = cfg.limiarSoloSeco + 10;
    salvarConfiguracao();
    publicarConfiguracao();
    publicarResposta(acao, true, "configuracao salva");

  } else if (strcmp(acao, "publicar_agora") == 0) {
    publicarTelemetria();
    publicarResposta(acao, true, "telemetria enviada");

  } else if (strcmp(acao, "reiniciar") == 0) {
    publicarResposta(acao, true, "reiniciando");
    pararIrrigacao("reinicio");
    mqtt.loop();
    delay(500);
    ESP.restart();

  } else {
    publicarResposta(acao, false, "acao desconhecida");
  }
}

// =====================================================================
//  Rede
// =====================================================================
void montarTopicos() {
  if (strlen(DISPOSITIVO_ID) > 0) {
    idDispositivo = DISPOSITIVO_ID;
  } else {
    uint64_t mac = ESP.getEfuseMac();
    char id[20];
    snprintf(id, sizeof(id), "caju-%06llx", (unsigned long long)(mac >> 24) & 0xFFFFFF);
    idDispositivo = id;
  }
  String base = String(MQTT_TOPICO_BASE) + "/" + idDispositivo;
  tTelemetria = base + "/telemetria";
  tAlertas    = base + "/alertas";
  tStatus     = base + "/status";
  tComando    = base + "/comando";
  tResposta   = base + "/comando/resposta";
  tConfig     = base + "/config";
}

void manterMqtt() {
  digitalWrite(PINO_LED_STATUS, mqtt.connected() ? HIGH : LOW);
  if (mqtt.connected()) { mqtt.loop(); return; }
  if (WiFi.status() != WL_CONNECTED) return;
  if (millis() - ultimaReconexao < INTERVALO_RECONEXAO_MS) return;
  ultimaReconexao = millis();

  Serial.printf("[MQTT] Conectando a %s...\n", MQTT_HOST);
  const char* usuario = strlen(MQTT_USUARIO) ? MQTT_USUARIO : nullptr;
  const char* senha   = strlen(MQTT_SENHA) ? MQTT_SENHA : nullptr;
  // Last Will: se a ESP cair, o broker publica "offline" no tópico de status
  bool ok = mqtt.connect(idDispositivo.c_str(), usuario, senha,
                         tStatus.c_str(), 1, true, "{\"online\":false}");
  if (!ok) {
    Serial.printf("[MQTT] Falha (estado %d). Nova tentativa em %lu s.\n",
                  mqtt.state(), INTERVALO_RECONEXAO_MS / 1000);
    return;
  }
  Serial.println("[MQTT] Conectado.");
  mqtt.subscribe(tComando.c_str(), 1);

  JsonDocument st;
  st["online"] = true;
  st["ip"] = WiFi.localIP().toString();
  st["firmware"] = "estacao-caju-esp32 1.0";
  publicarJson(tStatus, st, true);
  publicarConfiguracao();
}

// =====================================================================
//  Setup / Loop
// =====================================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n==============================================");
  Serial.println("   ESTACAO DE MONITORAMENTO DE CAJUEIROS - ESP32");
  Serial.println("==============================================");

  pinMode(PINO_RELE, OUTPUT);
  definirRele(false);                 // bomba desligada antes de tudo
  pinMode(PINO_CHUVA, INPUT);
  pinMode(PINO_LED_CHUVA, OUTPUT);
  pinMode(PINO_BUZZER, OUTPUT);
  pinMode(PINO_LED_STATUS, OUTPUT);
  digitalWrite(PINO_LED_CHUVA, LOW);

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);     // faixa de ~0 a 3,1 V

  carregarConfiguracao();
  montarTopicos();
  Serial.printf("Dispositivo: %s\nTopicos: %s/%s/...\n",
                idDispositivo.c_str(), MQTT_TOPICO_BASE, idDispositivo.c_str());

  dht.begin();
  Wire.begin(PINO_I2C_SDA, PINO_I2C_SCL);
  bmpOk = bmp.begin();
  Serial.println(bmpOk ? "[OK] BMP180 inicializado." : "[ERRO] Falha ao inicializar o BMP180!");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_SENHA);
  configTime(FUSO_SEGUNDOS, 0, NTP_SERVIDOR_1, NTP_SERVIDOR_2);

  mqtt.setServer(MQTT_HOST, MQTT_PORTA);
  mqtt.setCallback(aoReceberMensagem);
  mqtt.setBufferSize(1024);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(5);

  // A estação funciona offline: leitura, alarme de chuva e irrigação
  // automática continuam mesmo sem Wi-Fi.
  Serial.println("Iniciando leituras...\n");
}

void loop() {
  unsigned long agora = millis();

  atualizarChuva();
  atualizarBuzzer();
  manterMqtt();

  if (agora - ultimaLeitura >= INTERVALO_LEITURA_MS) {
    ultimaLeitura = agora;
    lerDHT();
    lerPressao();
    lerQualidadeAr();
    lerSolo();
    lerLuz();
    avaliarCultura();
    controlarIrrigacao();

    Serial.printf("T=%.1fC UR=%.0f%% DPV=%.2fkPa P=%.1fhPa Ar=%.0fppm Solo=%.0f%%(%d) Luz=%.0f%% Chuva=%s Irrig=%s\n",
                  L.tempAr, L.umidAr, L.dpv, L.pressaoMar, L.ppm, L.soloPct, L.soloBruto,
                  L.luzPct, L.chovendo ? "SIM" : "nao", irrigando ? "ON" : "off");
  }

  if (agora - ultimaTelemetria >= cfg.intervaloTelemetriaS * 1000UL) {
    ultimaTelemetria = agora;
    publicarTelemetria();
  }
}
