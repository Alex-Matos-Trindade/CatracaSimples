#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

#define SOLENOIDE PC13
#define SENSOR_1 PB0
#define SENSOR_2 PB1

#define GIRO_HORARIO PA7
#define GIRO_ANTI_HORARIO PA6
#define GIRO_DESEMPATE PA5

#define DE_RE PA4

const char msgPadraoL1[17]{"    LION TEC    "};
const char msgPadraoL2[17]{"CONTROLE ACESSO"};

class Sensores
{
private:
  uint8_t m_solenoide{};
  uint8_t m_sensor1{};
  uint8_t m_sensor2{};
  bool m_trava{};

public:
  Sensores() = default;
  Sensores(uint8_t solenoide, uint8_t sensor1, uint8_t sensor2, bool trava = true)
      : m_solenoide{solenoide}, m_sensor1{sensor1}, m_sensor2{sensor2}, m_trava{trava} {}

  void inicializar()
  {
    pinMode(m_solenoide, OUTPUT_OPENDRAIN);
    pinMode(m_sensor1, INPUT_PULLUP);
    pinMode(m_sensor2, INPUT_PULLUP);
    digitalWrite(m_solenoide, HIGH);
  }

  void setSolenoide(PinStatus s) { return digitalWrite(m_solenoide, s); }
  uint8_t getSensor1() { return digitalRead(m_sensor1); }
  uint8_t getSensor2() { return digitalRead(m_sensor2); }
  void setFlagTrava(bool flag) { m_trava = flag; }
  bool getFlagTrava() { return m_trava; }
};

// Declarações encaminhamento
void loopSensores();
void escreveDisplay(const char *linha1, const char *linha2);

class SerialPc : public Sensores
{
private:
  static constexpr uint8_t tamBufferSerialPC{64};
  char m_mensagemSerialPC[tamBufferSerialPC]{};
  uint8_t m_indiceBuffer{};
  bool m_descarta{};
  unsigned long m_tempoUltimoBytePC{}; // Registra o tempo do último byte que passou pelo cabo

public:
  SerialPc()
      : m_indiceBuffer{0}, m_descarta{false}, m_tempoUltimoBytePC{0} {}

  void inicializar()
  {
    Serial2.begin(9600);
  }

  void separaDadosEdecide(char delimitador)
  {
    char linha1[17];
    char linha2[48];

    for (int i = 0; i < 16; i++)
    {
      linha1[i] = m_mensagemSerialPC[5 + i]; // 5 = cabeçalho "0Lion"
    }
    linha1[16] = '\0';

    int idxlinha2 = 0;
    int idxOrigem = 21; // 16 caracteres da linha1 + 5 do cabeçalho
    // Enquanto não encontrar o delimitador ou o final da string, copia os caracteres para linha2
    while (m_mensagemSerialPC[idxOrigem] != 'I' && m_mensagemSerialPC[idxOrigem] != '>' && m_mensagemSerialPC[idxOrigem] != '\0')
    {
      linha2[idxlinha2] = m_mensagemSerialPC[idxOrigem];
      idxlinha2++;
      idxOrigem++;
    }
    linha2[idxlinha2] = '\0';

    Serial.println(linha1);
    Serial.println(linha2);
    escreveDisplay(linha1, linha2);

    unsigned long tempoMsgPresa{millis()};
    if (delimitador == 'I')
    {
      setFlagTrava(false);
      while (digitalRead(SENSOR_1) && digitalRead(SENSOR_2) && millis() - tempoMsgPresa < 10000)
        ;
      loopSensores();
      escreveDisplay(msgPadraoL1, msgPadraoL2);
      setFlagTrava(true);
    }
    else
    {
      while (digitalRead(SENSOR_1) && digitalRead(SENSOR_2) && millis() - tempoMsgPresa < 5000)
        ;
      if (millis() - tempoMsgPresa < 5000)
        digitalWrite(SOLENOIDE, LOW);
      loopSensores();
      escreveDisplay(msgPadraoL1, msgPadraoL2);
    }
  }

  void entradaDadosPC()
  {
    // Desativa a trava de descarte se já se passaram 15ms desde o último byte recebido
    if (m_descarta && (millis() - m_tempoUltimoBytePC > 15))
    {
      m_descarta = false; // Desativa a trava e aceita novos eventos futuros
    }
    // Lê entrada serial
    while (Serial2.available() > 0)
    {
      char caractereAtual = Serial2.read();
      m_tempoUltimoBytePC = millis();
      // Se a trava estiver ativa, apenas consome o byte e joga no lixo
      if (m_descarta)
      {
        continue;
      }

      if (m_indiceBuffer >= tamBufferSerialPC - 1)
      {
        m_indiceBuffer = 0;
      }

      m_mensagemSerialPC[m_indiceBuffer] = caractereAtual;
      m_indiceBuffer++;
      m_mensagemSerialPC[m_indiceBuffer] = '\0';

      // Terminador trava ou libera
      if (caractereAtual == 'I' || caractereAtual == '>')
      {
        separaDadosEdecide(caractereAtual);
        m_indiceBuffer = 0;

        // ATIVAÇÃO IMEDIATA: Entra em modo descarte direto, sem testar o .available()
        // Tudo o que chegar na sequência será ignorado até o silêncio de 15ms acontecer
        m_descarta = true;
      }
    }
  }
};
// Declaração de função para leitura dos sensores
void leSensor(uint8_t leitura1, uint8_t leitura2);
Sensores sensorStatus{SOLENOIDE, SENSOR_1, SENSOR_2};

class RS485 : public Sensores
{
private:
  static const size_t qtdeBytes{20};        // Quantidade de bytes esperados
  const unsigned long maxTempoRecepcao{50}; // Tempo máximo para receber os 20 bytes
  char bufferFacial[qtdeBytes + 1];         // +1 para o terminador nulo '\0'
  size_t indice{};
  unsigned long ultimoByteMillis{};
  unsigned long ultimoEnvioMillis{};
  uint8_t de_re{};

public:
  RS485(uint8_t de_re) : de_re{de_re}, indice{0}, ultimoByteMillis{0}, ultimoEnvioMillis{0} {}

  void inicializar()
  {
    Serial1.begin(115200);
    pinMode(de_re, OUTPUT);
    digitalWrite(de_re, LOW); // Inicialmente em modo recepção
  }

  void entradaDadosRS485()
  {
    // 1. Verifica timeout: se começou a receber um pacote e parou no meio, descarta lixo
    if (indice > 0 && (millis() - ultimoByteMillis > maxTempoRecepcao))
    {
      indice = 0;
    }

    // 2. Lê os bytes disponíveis na USART1 (RS-485)
    while (Serial1.available() > 0)
    {
      char c = (char)Serial1.read();
      ultimoByteMillis = millis();

      // Garante que apenas dígitos ASCII ('0' a '9') entrem no buffer
      if (c >= '0' && c <= '9')
      {
        bufferFacial[indice++] = c;

        // Quando completar os 20 bytes exatos:
        if (indice == qtdeBytes)
        {
          bufferFacial[qtdeBytes] = '\0'; // Finaliza a string C

          // Converte de string ("00000000000000000042") para número inteiro (42)
          uint64_t userID = strtoull(bufferFacial, NULL, 10);

          // Envia pela segunda porta serial (USART2)
          Serial2.print('0');
          Serial2.print(userID);
          ultimoEnvioMillis = millis();
          escreveDisplay("  Consultando...", "");

          while (Serial2.available() == 0 && millis() - ultimoEnvioMillis < 5000)
          {
            leSensor(sensorStatus.getSensor1(), sensorStatus.getSensor2());
          }

          if (millis() - ultimoEnvioMillis > 4900)
          {
            escreveDisplay("  Consultando...", "  Sem Resposta");
            delay(2000);

            escreveDisplay(msgPadraoL1, msgPadraoL2);
          }
          // Reseta o índice para o próximo reconhecimento
          indice = 0;
        }
      }
      else
      {
        // Se chegou algum byte inválido/ruído na linha, reseta o sincronismo
        indice = 0;
      }
    }
  }
};

class ConfigGiro
{
private:
  uint8_t m_horario{};
  uint8_t m_antiHorario{};
  uint8_t m_desempate{};

public:
  ConfigGiro(uint8_t horario, uint8_t antiHorario, uint8_t desempate)
      : m_horario{static_cast<uint8_t>(digitalRead(horario))}, m_antiHorario{static_cast<uint8_t>(digitalRead(antiHorario))}, m_desempate{static_cast<uint8_t>(digitalRead(desempate))}
  {
  }

  void inicializar()
  {
    pinMode(m_horario, INPUT);
    pinMode(m_antiHorario, INPUT);
    pinMode(m_desempate, INPUT);
  }

  uint8_t getHorario() { return m_horario; }
  uint8_t getAntiHorario() { return m_antiHorario; }
  uint8_t getGiroDesempate() { return m_desempate; }
};

LiquidCrystal_I2C lcd(0x27, 16, 2); // Inicializa o display LCD no endereço 0x27
SerialPc serialPC{};
RS485 facial{DE_RE};
// Sensores sensorStatus{SOLENOIDE, SENSOR_1, SENSOR_2};
ConfigGiro conf{GIRO_HORARIO, GIRO_ANTI_HORARIO, GIRO_DESEMPATE};

void setup()
{
  Serial.begin(115200); // monitor serial
  // Inicializa o I2C nos pinos PB7 (SDA) e PB6 (SCL)
  Wire.begin(PB7, PB6);

  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("    Lion Tec    ");
  lcd.setCursor(0, 1);
  lcd.print("    Rev. 3.0    ");
  delay(5000);

  serialPC.inicializar();
  facial.inicializar();
  sensorStatus.inicializar();
  conf.inicializar();

  escreveDisplay(msgPadraoL1, msgPadraoL2);
}

// Aciona o solenoide enquanto sensor estiver cortado
void loopSensores()
{
  while (sensorStatus.getSensor1() == LOW || sensorStatus.getSensor2() == LOW)
    ;
  sensorStatus.setSolenoide(HIGH);
}

void escreveDisplay(const char *linha1, const char *linha2)
{
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print(linha1);
  lcd.setCursor(0, 1);
  lcd.print(linha2);
}

void leSensor(uint8_t leitura1, uint8_t leitura2)
{
  // Grava a configuração do giro
  static uint8_t giroHorario{conf.getHorario()};
  static uint8_t giroAntiHorario{conf.getAntiHorario()};
  static uint8_t giroDesempate{conf.getGiroDesempate()};
  static uint8_t trava{sensorStatus.getFlagTrava()};

  ////////////////// SENDOR 1 ////////////////////////
  if (!leitura1)
  {
    if (giroHorario && giroAntiHorario)
    {
      if (trava)
      {
        sensorStatus.setSolenoide(LOW);
        escreveDisplay(" ACESSO NEGADO", "");
      }
      else if (giroDesempate)
      {
        escreveDisplay("    Entrando", "");
      }
      else
      {
        escreveDisplay("     Saindo", "");
      }
    }
    else if (!giroHorario && !giroAntiHorario)
    {
      if (giroDesempate)
      {
        escreveDisplay("SEMPRE LIBERADO", "    Entrando");
      }
      else
      {
        escreveDisplay("SEMPRE LIBERADO", "     Saindo");
      }
    }
    else if (giroHorario)
    {
      if (trava)
      {
        sensorStatus.setSolenoide(LOW);
        escreveDisplay(" ACESSO NEGADO", "");
      }
      else
      {
        escreveDisplay("    Entrando", "");
      }
    }
    else
    {
      escreveDisplay("     Saindo", "");
    }

    loopSensores();
    escreveDisplay(msgPadraoL1, msgPadraoL2);
  }

  ////////////////// SENDOR 2 ////////////////////////
  if (!leitura2)
  {
    if (giroAntiHorario && giroHorario)
    {
      if (trava)
      {
        sensorStatus.setSolenoide(LOW);
        escreveDisplay(" ACESSO NEGADO", "");
      }
      else if (!giroDesempate)
      {
        escreveDisplay("    Entrando", "");
      }
      else
      {
        escreveDisplay("     Saindo", "");
      }
    }
    else if (!giroAntiHorario && !giroHorario)
    {
      if (!giroDesempate)
      {
        escreveDisplay("SEMPRE LIBERADO", "    Entrando");
      }
      else
      {
        escreveDisplay("SEMPRE LIBERADO", "     Saindo");
      }
    }
    else if (giroAntiHorario)
    {
      if (trava)
      {
        sensorStatus.setSolenoide(LOW);
        escreveDisplay(" ACESSO NEGADO", "");
      }
      else
      {
        escreveDisplay("    Entrando", "");
      }
    }
    else
    {
      escreveDisplay("     Saindo", "");
    }

    loopSensores();
    escreveDisplay(msgPadraoL1, msgPadraoL2);
  }
}

void loop()
{
  // Lê o buffer serial
  serialPC.entradaDadosPC();
  // Lê o buffer RS485
  facial.entradaDadosRS485();
  // Lê o estado atual dos sensores
  leSensor(sensorStatus.getSensor1(), sensorStatus.getSensor2());
}

/*#include <Arduino.h>

//const int PIN_RS485_DIR = PA8;



//codigo programa lion tec
//const char SENHA[] = "7";
//---const size_t TAMANHO_SENHA = sizeof(SENHA);

void setup() {
  // USART1 (PA10/PA9): Deve bater com o baudrate do Control iD (115200)
  Serial1.begin(115200);
  // USART2 (PA3/PA2): Porta serial de destino
  Serial2.begin(9600);
}

void loop() {
  // 1. Verifica timeout: se começou a receber um pacote e parou no meio, descarta lixo
  if (indice > 0 && (millis() - ultimoByteMillis > maxTempoRecepcao)) {
    indice = 0;
  }

  // 2. Lê os bytes disponíveis na USART1 (RS-485)
  while (Serial1.available() > 0) {
    char c = (char)Serial1.read();
    ultimoByteMillis = millis();

    // Garante que apenas dígitos ASCII ('0' a '9') entrem no buffer
    if (c >= '0' && c <= '9') {
      bufferFacial[indice++] = c;

      // Quando completar os 20 bytes exatos:
      if (indice == qtdeBytes) {
        bufferFacial[qtdeBytes] = '\0'; // Finaliza a string C

        // Converte de string ("00000000000000000042") para número inteiro (42)
        uint64_t userID = strtoull(bufferFacial, NULL, 10);

        // Envia pela segunda porta serial (USART2)
        ////////Serial2.println((unsigned long)userID);
        Serial2.print('0');
        Serial2.print(userID);

        // Reseta o índice para o próximo reconhecimento
        indice = 0;
      }
    } else {
      // Se chegou algum byte inválido/ruído na linha, reseta o sincronismo
      indice = 0;
    }
  }
}*/