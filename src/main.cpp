#include <Arduino.h>

uint8_t buffer[128];
uint16_t quantidade = 0;

uint32_t ultimoByte = 0;

void imprimirQuadro()
{
    if (quantidade == 0)
        return;

    Serial.print("FRAME [");
    Serial.print(quantidade);
    Serial.print(" bytes]: ");

    for (uint16_t i = 0; i < quantidade; i++)
    {
        if (buffer[i] < 0x10)
            Serial.print("0");

        Serial.print(buffer[i], HEX);
        Serial.print(" ");
    }

    Serial.println();

    quantidade = 0;
}

void setup()
{
    Serial.begin(115200);

    while (!Serial)
    {
        delay(100);
    }

    Serial.println("USB CDC OK");

    Serial1.begin(115200, SERIAL_8N1);

    Serial.println("USART1: 115200 8N1");
    Serial.println("CAPTURA RS485 INICIADA");
}

void loop()
{
    while (Serial1.available() > 0)
    {
        uint8_t dado = Serial1.read();

        if (quantidade < sizeof(buffer))
        {
            buffer[quantidade++] = dado;
        }
        else
        {
            imprimirQuadro();
            buffer[quantidade++] = dado;
        }

        ultimoByte = micros();
    }

    if (quantidade > 0 &&
        (uint32_t)(micros() - ultimoByte) >= 3000)
    {
        imprimirQuadro();
    }
}