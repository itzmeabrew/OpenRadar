// Animated clock character for UNO R4 Minima, using the same wiring
// as UnoR4MatrixTest. Keep the separate 5 V panel supply and common ground.
// R1/G1/B1: D2/D3/D4, R2/G2/B2: D5/D6/D7, A/B/C/D: D8/D9/D10/D11.
// CLK: D12, LAT: D13, OE: A0. Panel E remains disconnected.
// Two-bit RGB brightness uses timer-driven scanning and fast UNO R4 port writes.

#include <FspTimer.h>
#include <time.h>

const int R1 = 2, G1 = 3, BLUE1 = 4;
const int R2 = 5, G2 = 6, BLUE2 = 7;
const int ROW_A = 8, ROW_B = 9, ROW_C = 10, ROW_D = 11;
const int CLK = 12, LAT = 13, OE = A0;

// Each byte holds two bits per channel: red 0-1, green 2-3, blue 4-5.
// Two framebuffers let the timer refresh one while loop() paints the other.
uint8_t buffers[2][32][64];
uint8_t (*pixels)[64] = buffers[1];
volatile uint8_t front = 0;
volatile bool frameReady = false;
FspTimer scanTimer;
bool clockSet = false;
time_t clockSeconds = 0;
uint32_t lastSecondTick = 0;
char timeInput[106];
uint8_t timeInputLength = 0;
bool inputOverflow = false;
bool chatEnabled = false;
char chatMessage[101] = "";
uint32_t chatStarted = 0;
void scanRow(timer_callback_args_t *);

bool startScanTimer() {
  uint8_t type;
  int8_t channel = FspTimer::get_available_timer(type);
  if (channel < 0) return false;
  return scanTimer.begin(TIMER_MODE_PERIODIC, type, channel, 5000.0f, 0.0f, scanRow) &&
         scanTimer.setup_overflow_irq() && scanTimer.open() && scanTimer.start();
}

void setup() {
  pinMode(OE, OUTPUT);
  digitalWrite(OE, HIGH);
  const int outputs[] = {R1, G1, BLUE1, R2, G2, BLUE2,
                         ROW_A, ROW_B, ROW_C, ROW_D, CLK, LAT};
  for (int pin : outputs) pinMode(pin, OUTPUT);
  digitalWrite(CLK, LOW);
  digitalWrite(LAT, LOW);
  Serial.begin(115200);
  if (!startScanTimer()) Serial.println("Display timer setup failed");
  Serial.println("Set local time: YYYY-MM-DD HH:MM:SS");
  Serial.println("Send CHAT your message to talk, or OFF to close chat.");
}

// Two bits for each colour channel make orange possible.
const uint8_t ORANGE = 3 | (1 << 2);
const uint8_t GOLD = 3 | (2 << 2);
const uint8_t DARK = 1;
const uint8_t WHITE = 63;
const uint8_t BLACK = 0;

void putPixel(int x, int y, uint8_t colour) {
  if (x >= 0 && x < 64 && y >= 0 && y < 32)
    pixels[y][x] = colour;
}

// Draw a line by stepping along its two axes.
void line(int x0, int y0, int x1, int y1, uint8_t colour) {
  int steps = max(abs(x1 - x0), abs(y1 - y0));
  if (!steps) {
    putPixel(x0, y0, colour);
    return;
  }
  for (int i = 0; i <= steps; i++)
    putPixel(x0 + (x1 - x0) * i / steps,
             y0 + (y1 - y0) * i / steps, colour);
}

// Fill an oval using the integer equation of an ellipse.
void oval(int cx, int cy, int rx, int ry, uint8_t colour) {
  for (int y = -ry; y <= ry; y++)
    for (int x = -rx; x <= rx; x++)
      if (x*x*ry*ry + y*y*rx*rx <= rx*rx*ry*ry)
        putPixel(cx+x, cy+y, colour);
}

// Small 3 by 5 font for the time and date.
void drawClockText(const char *text, int x, int y, int scale) {
  const char *digits[] = {"75557", "26227", "71747", "71717", "55711",
                          "74717", "74757", "71111", "75757", "75717"};
  const char *letters[] = {"25755","65656","34443","65556","74647","74644",
                           "34553","55755","72227","11152","55655","44447",
                           "55555","65555","25552","65644","25573","65655",
                           "34216","72222","55557","55552","55775","55255",
                           "55222","71247"};
  while (*text) {
    char ch = *text++;
    if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    const char *rows = ch >= '0' && ch <= '9' ? digits[ch - '0'] :
                       ch >= 'A' && ch <= 'Z' ? letters[ch - 'A'] :
                       ch == ':' ? "02020" : ch == '-' ? "00700" :
                       ch == '.' ? "00002" : ch == '!' ? "22202" :
                       ch == '?' ? "71102" : "00000";
    for (int row = 0; row < 5; row++)
      for (int col = 0; col < 3; col++)
        if ((rows[row] - '0') & (4 >> col))
          for (int dy = 0; dy < scale; dy++)
            for (int dx = 0; dx < scale; dx++)
              putPixel(x + col * scale + dx, y + row * scale + dy, WHITE);
    x += 4 * scale;
  }
}

// Validate the exact local date and time typed in Serial Monitor.
bool setClock(const char *input, uint32_t now) {
  if (strlen(input) != 19 || input[4] != '-' || input[7] != '-' ||
      input[10] != ' ' || input[13] != ':' || input[16] != ':') return false;
  for (int i = 0; i < 19; i++) {
    if (i == 4 || i == 7 || i == 10 || i == 13 || i == 16) continue;
    if (input[i] < '0' || input[i] > '9') return false;
  }
  int year, month, day, hour, minute, second;
  if (sscanf(input, "%4d-%2d-%2d %2d:%2d:%2d",
             &year, &month, &day, &hour, &minute, &second) != 6) return false;
  const int monthDays[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (year < 2020 || year > 2099 || month < 1 || month > 12 ||
      hour > 23 || minute > 59 || second > 59) return false;
  int limit = monthDays[month - 1];
  if (month == 2 && year % 4 == 0) limit++;
  if (day < 1 || day > limit) return false;
  tm value = {};
  value.tm_year = year - 1900;
  value.tm_mon = month - 1;
  value.tm_mday = day;
  value.tm_hour = hour;
  value.tm_min = minute;
  value.tm_sec = second;
  value.tm_isdst = 0;
  time_t epoch = mktime(&value);
  if (epoch == (time_t)-1) return false;
  clockSeconds = epoch;
  lastSecondTick = now;
  clockSet = true;
  return true;
}

void drawFrame(unsigned long now) {
  memset(pixels, 0, sizeof(buffers[0]));
  // Alternate the animated character with a readable time and date.
  if (!chatEnabled && (now / 6000) % 2) {
    if (!clockSet) {
      drawClockText("--:--", 12, 4, 2);
      drawClockText("---- -- --", 12, 23, 1);
    } else {
      tm *value = localtime(&clockSeconds);
      if (value) {
        char text[20];
        snprintf(text, sizeof(text), "%02d:%02d",
                 value->tm_hour, value->tm_min);
        drawClockText(text, 12, 4, 2);
        snprintf(text, sizeof(text), "%04d-%02d-%02d",
                 value->tm_year + 1900, value->tm_mon + 1, value->tm_mday);
        drawClockText(text, 12, 23, 1);
      }
    }
    return;
  }
  bool blink = now % 4000 < 210;
  // During chat, cycle through cheerful, curious and winking expressions.
  int expression = chatEnabled ? ((now - chatStarted) / 3000) % 3 : 0;
  bool mouthOpen = chatEnabled && ((now - chatStarted) / 220) % 3 != 0;
  int wave = (now / 450) % 2;
  int hop = (now / 650) % 2;
  int cy = 13 - hop;

  // Small golden rays evoke the reference's retro clock background.
  for (int i = 0; i < 12; i++) {
    float angle = i * PI / 6.0f + (now % 12000) * TWO_PI / 12000;
    int x0 = 32 + (int)(20 * cos(angle));
    int y0 = 15 + (int)(13 * sin(angle));
    int x1 = 32 + (int)(25 * cos(angle));
    int y1 = 15 + (int)(16 * sin(angle));
    line(x0, y0, x1, y1, DARK);
  }

  // Arms and legs sit behind the round clock body.
  line(22, cy+4, 15, cy+7, ORANGE);
  line(15, cy+7, 10, cy+2, GOLD);
  oval(9, cy+1, 2, 3, WHITE);
  line(42, cy+3, 48, cy+5, ORANGE);
  line(48, cy+5, 49+wave*3, cy-3+wave*3, GOLD);
  oval(49+wave*3, cy-4+wave*3, 2, 3, WHITE);
  line(29, cy+10, 25, 28, DARK);
  line(35, cy+10, 38, 28-hop, DARK);
  oval(24, 29, 4, 2, WHITE);
  oval(39, 29-hop, 4, 2, WHITE);

  // Orange face, a dark inner ring and twelve clock markers.
  oval(32, cy, 12, 12, GOLD);
  oval(32, cy, 11, 11, DARK);
  oval(32, cy, 10, 10, ORANGE);
  for (int i = 0; i < 12; i++) {
    float angle = i * PI / 6.0f;
    int inner = i % 3 == 0 ? 8 : 9;
    line(32+(int)(inner*cos(angle)), cy+(int)(inner*sin(angle)),
         32+(int)(10*cos(angle)), cy+(int)(10*sin(angle)), DARK);
  }

  // Large vertical eyes with black pupils and white highlights.
  for (int eye = 28; eye <= 36; eye += 8) {
    if (blink || (expression == 2 && eye == 28)) {
      line(eye-2, cy, eye+2, cy, DARK);
    } else {
      oval(eye, cy-2, 3, 5, DARK);
      oval(eye, cy-2, 2, 4, WHITE);
      oval(eye-1, cy-1, 1, 3, BLACK);
      putPixel(eye-1, cy-3, WHITE);
    }
  }
  // Lift one eyebrow for a curious expression.
  if (expression == 1)
    line(33, cy-8, 38, cy-9, DARK);
  putPixel(32, cy+2, DARK);
  if (mouthOpen) {
    // Alternate an open mouth with a smile while text is scrolling.
    oval(32, cy+6, 3, 2, DARK);
    line(30, cy+5, 34, cy+5, WHITE);
  } else {
    oval(32, cy+6, 4, 2, DARK);
    oval(32, cy+6, 3, 1, WHITE);
  }

  if (chatEnabled) {
    // A dark speech window at the bottom keeps white text easy to read.
    for (int y = 23; y < 32; y++)
      for (int x = 0; x < 64; x++)
        putPixel(x, y, BLACK);
    line(0, 23, 63, 23, GOLD);
    line(0, 31, 63, 31, GOLD);
    // Scroll long messages from right to left and repeat with a short gap.
    int textWidth = strlen(chatMessage) * 4;
    int position = 63 - ((now - chatStarted) / 100 % (textWidth + 80));
    drawClockText(chatMessage, position, 25, 1);
  }
}

// The UNO R4 Minima places all six RGB pins and CLK on hardware port 1.
// PCNTR3 sets bits in its lower half and clears bits in its upper half.
// Change only the six RGB pins; leave other port outputs alone.
const uint32_t RGB_MASK = (1u << 5) | (1u << 4) | (1u << 3) |
                          (1u << 2) | (1u << 6) | (1u << 7);
const uint32_t CLOCK_MASK = 1u << 10;

// Send two pixels simultaneously, bypassing eight digitalWrite calls.
void shiftPixels(uint8_t upper, uint8_t lower, int plane) {
  upper >>= plane;
  lower >>= plane;
  uint32_t data = ((upper & 1u) << 5) |
                  ((upper & 4u) << 2) |
                  ((upper & 16u) >> 1) |
                  ((lower & 1u) << 2) |
                  ((lower & 4u) << 4) |
                  ((lower & 16u) << 3);
  R_PORT1->PCNTR3 = data | ((RGB_MASK & ~data) << 16);
  // Allow the data to settle before the rising clock edge.
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = CLOCK_MASK;
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = CLOCK_MASK << 16;
}

// The timer interrupt refreshes one row at a fixed interval, even while loop draws.
void scanRow(timer_callback_args_t *) {
  static uint8_t row = 0;
  static uint8_t slot = 0;
  int plane = slot == 0 ? 0 : 1; // Repeat the high bit for twice the brightness.
  digitalWrite(OE, HIGH);
  if (row == 0 && slot == 0 && frameReady) {
    front = 1 - front;
    frameReady = false;
  }
  for (int x = 0; x < 64; x++) {
    uint8_t upper = buffers[front][row][x];
    uint8_t lower = buffers[front][row + 16][x];
    shiftPixels(upper, lower, plane);
  }
  digitalWrite(ROW_A, row & 1 ? HIGH : LOW);
  digitalWrite(ROW_B, row & 2 ? HIGH : LOW);
  digitalWrite(ROW_C, row & 4 ? HIGH : LOW);
  digitalWrite(ROW_D, row & 8 ? HIGH : LOW);
  digitalWrite(LAT, HIGH);
  digitalWrite(LAT, LOW);
  digitalWrite(OE, LOW);
  // Keep the row visible until the next timer interrupt.
  if (++slot == 3) {
    slot = 0;
    row = (row + 1) % 16;
  }
}

void loop() {
  static unsigned long lastFrame = 0;
  static bool firstFrame = true;
  unsigned long now = millis();
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\n' || ch == '\r') {
      if (inputOverflow) {
        Serial.println("Message too long; maximum is 100 characters");
        inputOverflow = false;
        timeInputLength = 0;
        continue;
      }
      if (timeInputLength) {
        timeInput[timeInputLength] = '\0';
        if (strncmp(timeInput, "CHAT ", 5) == 0 && timeInputLength > 5) {
          strncpy(chatMessage, timeInput + 5, sizeof(chatMessage) - 1);
          chatMessage[sizeof(chatMessage) - 1] = '\0';
          chatEnabled = true;
          chatStarted = now;
          Serial.println("Chat enabled");
        } else if (strcmp(timeInput, "OFF") == 0) {
          chatEnabled = false;
          Serial.println("Chat closed");
        } else {
          Serial.println(setClock(timeInput, now) ? "Clock set" :
                         "Use CHAT message, OFF, or YYYY-MM-DD HH:MM:SS");
        }
        timeInputLength = 0;
      }
    } else if (inputOverflow) {
      continue;
    } else if (timeInputLength < sizeof(timeInput) - 1) {
      timeInput[timeInputLength++] = ch;
    } else {
      inputOverflow = true;
    }
  }
  if (clockSet) {
    uint32_t seconds = (now - lastSecondTick) / 1000;
    clockSeconds += seconds;
    lastSecondTick += seconds * 1000;
  }
  // Never overwrite the pending frame before the timer has displayed it.
  if (!frameReady && (firstFrame || now - lastFrame >= 70)) {
    pixels = buffers[1 - front];
    drawFrame(now);
    // Publish the completed image for swapping at the next frame boundary.
    __DMB();
    frameReady = true;
    firstFrame = false;
    lastFrame = now;
  }
}
