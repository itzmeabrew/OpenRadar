// 64 x 32 HUB75 test for the Arduino UNO R4 Minima.
// Cycles through red, green, blue, and white without a display library.
// Assumes a standard HUB75 input and 1/16 scan with row signals A through D.
// Power the panel from a separate regulated 5 V supply and connect grounds.
// Connect by the panel's printed signal names and verify the input connector.
// R1/G1/B1: D2/D3/D4, R2/G2/B2: D5/D6/D7, A/B/C/D: D8/D9/D10/D11.
// CLK: D12, LAT: D13, OE: A0, panel GND: Arduino GND.

const int R1 = 2;
const int G1 = 3;
const int BLUE1 = 4;  // Arduino already defines B1 as a binary constant.
const int R2 = 5;
const int G2 = 6;
const int BLUE2 = 7;

const int ROW_A = 8;
const int ROW_B = 9;
const int ROW_C = 10;
const int ROW_D = 11;

const int CLK = 12;
const int LAT = 13;
const int OE = A0;  // LOW enables the panel output.
const unsigned long COLOUR_TIME_MS = 5000;
const uint32_t CLOCK_MASK = 1u << 10; // D12 is port 1, bit 10 on UNO R4 Minima.

void setup() {
  // Keep the panel blank while setting up the other signals.
  pinMode(OE, OUTPUT);
  digitalWrite(OE, HIGH);
  Serial.begin(115200);

  pinMode(R1, OUTPUT);
  pinMode(G1, OUTPUT);
  pinMode(BLUE1, OUTPUT);
  pinMode(R2, OUTPUT);
  pinMode(G2, OUTPUT);
  pinMode(BLUE2, OUTPUT);

  pinMode(ROW_A, OUTPUT);
  pinMode(ROW_B, OUTPUT);
  pinMode(ROW_C, OUTPUT);
  pinMode(ROW_D, OUTPUT);
  pinMode(CLK, OUTPUT);
  pinMode(LAT, OUTPUT);

  digitalWrite(CLK, LOW);
  digitalWrite(LAT, LOW);
}

void loop() {
  // Select a new colour every five seconds while continuously refreshing.
  unsigned long colour = (millis() / COLOUR_TIME_MS) % 4;
  // Report each change over USB. Keep scanning even with the monitor closed.
  static int lastColour = -1;
  if (Serial && lastColour != (int)colour) {
    const char *names[] = {"RED", "GREEN", "BLUE", "WHITE"};
    Serial.print("HUB75 test: ");
    Serial.println(names[colour]);
    lastColour = colour;
  }
  bool red = (colour == 0 || colour == 3);
  bool green = (colour == 1 || colour == 3);
  bool blue = (colour == 2 || colour == 3);

  // Each row address controls one row in each half of the panel.
  for (int row = 0; row < 16; row++) {
    digitalWrite(OE, HIGH);

    digitalWrite(R1, red);
    digitalWrite(G1, green);
    digitalWrite(BLUE1, blue);
    digitalWrite(R2, red);
    digitalWrite(G2, green);
    digitalWrite(BLUE2, blue);

    // Clock 64 identical colour values into the panel's shift registers.
    for (int column = 0; column < 64; column++) {
      // Fast clock pulses through the UNO R4 port set/reset register.
      R_PORT1->PCNTR3 = CLOCK_MASK;
      __NOP(); __NOP(); __NOP(); __NOP();
      R_PORT1->PCNTR3 = CLOCK_MASK << 16;
      __NOP(); __NOP(); __NOP(); __NOP();
    }

    digitalWrite(ROW_A, (row & 1) ? HIGH : LOW);
    digitalWrite(ROW_B, (row & 2) ? HIGH : LOW);
    digitalWrite(ROW_C, (row & 4) ? HIGH : LOW);
    digitalWrite(ROW_D, (row & 8) ? HIGH : LOW);

    digitalWrite(LAT, HIGH);
    digitalWrite(LAT, LOW);
    digitalWrite(OE, LOW);
    delayMicroseconds(150);
    digitalWrite(OE, HIGH);
  }
}
