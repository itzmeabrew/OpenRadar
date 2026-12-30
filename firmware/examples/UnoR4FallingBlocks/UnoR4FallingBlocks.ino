// Self-playing retro falling-block puzzle for UNO R4 Minima, using the same wiring
// as UnoR4MatrixTest. Keep the separate 5 V panel supply and common ground.
// R1/G1/B1: D2/D3/D4, R2/G2/B2: D5/D6/D7, A/B/C/D: D8/D9/D10/D11.
// CLK: D12, LAT: D13, OE: A0. Panel E remains disconnected.
// Timer-driven refresh uses 64 colours and fast UNO R4 port writes.

#include <FspTimer.h>

const int R1 = 2, G1 = 3, BLUE1 = 4;
const int R2 = 5, G2 = 6, BLUE2 = 7;
const int ROW_A = 8, ROW_B = 9, ROW_C = 10, ROW_D = 11;
const int CLK = 12, LAT = 13, OE = A0;

// Each byte stores two bits per channel: red 0-1, green 2-3, blue 4-5.
// Two framebuffers let the timer refresh one while loop() paints the other.
uint8_t buffers[2][32][64];
uint8_t (*pixels)[64] = buffers[1];
volatile uint8_t front = 0;
volatile bool frameReady = false;
FspTimer scanTimer;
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
}

// A compact 10-by-15 playfield, with two pixels per cell.
const int COLS = 10, ROWS = 15;
const uint8_t WHITE = 63, DIM = 16;
const uint8_t colours[] = {60, 11, 12, 51, 15, 48};
uint8_t board[ROWS][COLS] = {};

// Original mix of three-cell and five-cell pieces.
struct Piece { uint8_t count; int8_t x[5], y[5]; };
Piece rotatePiece(Piece p);
bool fits(const Piece &p, int x, int y);
int evaluate(const Piece &p, int x, int y);
const Piece shapes[] = {
  {3, {0,1,2}, {0,0,0}},
  {3, {0,0,1}, {0,1,1}},
  {5, {0,1,2,1,1}, {0,0,0,1,2}},
  {5, {0,0,0,1,2}, {0,1,2,2,2}},
  {5, {0,1,1,2,2}, {0,0,1,1,2}},
  {5, {0,1,2,0,1}, {0,0,0,1,1}}
};
Piece active;
int pieceX = 0, pieceY = 0, type = 0, nextType = 0;
bool falling = false;
unsigned long score = 0, lines = 0, highScore = 0;
uint16_t clearingRows = 0;
uint32_t animationStarted = 0;
bool gameOver = false;
const char *digits[] = {"75557","26227","71747","71717","55711",
                        "74717","74757","71111","75757","75717"};

void pixel(int x, int y, uint8_t colour) {
  if (x >= 0 && x < 64 && y >= 0 && y < 32) pixels[y][x] = colour;
}

void cell(int x, int y, uint8_t colour) {
  pixel(x,y,colour); pixel(x+1,y,colour);
  pixel(x,y+1,colour); pixel(x+1,y+1,colour);
}

// Rotate and normalize to the top-left corner.
Piece rotatePiece(Piece p) {
  int minX = 9, minY = 9;
  for (int i=0; i<p.count; i++) {
    int oldX = p.x[i];
    p.x[i] = -p.y[i]; p.y[i] = oldX;
    minX = min(minX,int(p.x[i])); minY = min(minY,int(p.y[i]));
  }
  for (int i=0; i<p.count; i++) { p.x[i]-=minX; p.y[i]-=minY; }
  return p;
}

bool fits(const Piece &p, int x, int y) {
  for (int i=0; i<p.count; i++) {
    int cx=x+p.x[i], cy=y+p.y[i];
    if (cx<0 || cx>=COLS || cy<0 || cy>=ROWS || board[cy][cx]) return false;
  }
  return true;
}

// Evaluate completed rows, height and trapped empty cells.
int evaluate(const Piece &p, int x, int y) {
  uint8_t trial[ROWS][COLS];
  memcpy(trial, board, sizeof(trial));
  for (int i=0; i<p.count; i++) trial[y+p.y[i]][x+p.x[i]]=1;
  int complete=0, height=0, holes=0, bump=0, previous=0;
  for (int r=0; r<ROWS; r++) {
    bool full=true;
    for (int c=0; c<COLS; c++) if (!trial[r][c]) full=false;
    if (full) complete++;
  }
  for (int c=0; c<COLS; c++) {
    int h=0;
    for (int r=0; r<ROWS; r++) {
      if (trial[r][c] && !h) h=ROWS-r;
      if (h && !trial[r][c]) holes++;
    }
    height+=h;
    if (c) bump+=abs(h-previous);
    previous=h;
  }
  return 100*complete - 4*height - 18*holes - 3*bump;
}

// Choose the best legal landing position and animate the descent.
bool spawn() {
  type=nextType;
  Piece candidate=shapes[type];
  int best=-100000;
  bool found=false;
  for (int rotation=0; rotation<4; rotation++) {
    for (int x=0; x<COLS; x++) {
      if (!fits(candidate,x,0)) continue;
      int y=0;
      while (fits(candidate,x,y+1)) y++;
      int value=evaluate(candidate,x,y);
      if (value>best) {
        best=value; active=candidate; pieceX=x; found=true;
      }
    }
    candidate=rotatePiece(candidate);
  }
  pieceY=0;
  if (found) nextType=random(6);
  return found;
}

void updateGame(unsigned long now) {
  if (gameOver) {
    if (now - animationStarted < 1800) return;
    memset(board, 0, sizeof(board));
    score = 0;
    lines = 0;
    gameOver = false;
    return;
  }
  if (clearingRows) {
    if (now - animationStarted < 500) return;
    int cleared = 0;
    int destination = ROWS - 1;
    for (int y = ROWS - 1; y >= 0; y--) {
      if (clearingRows & (1u << y)) {
        cleared++;
      } else {
        if (destination != y) memcpy(board[destination], board[y], COLS);
        destination--;
      }
    }
    while (destination >= 0) memset(board[destination--], 0, COLS);
    clearingRows = 0;
    lines += cleared;
    score += 100 * cleared * cleared;
    if (score > highScore) highScore = score;
    return;
  }
  if (!falling) {
    if (!spawn()) {
      gameOver = true;
      animationStarted = now;
      return;
    }
    falling=true;
    return;
  }
  if (fits(active,pieceX,pieceY+1)) { pieceY++; return; }
  for (int i=0; i<active.count; i++)
    board[pieceY+active.y[i]][pieceX+active.x[i]]=colours[type];
  for (int y=ROWS-1; y>=0; y--) {
    bool full=true;
    for (int x=0; x<COLS; x++) if (!board[y][x]) full=false;
    if (full) clearingRows |= 1u << y;
  }
  if (clearingRows) animationStarted = now;
  score+=5;
  if (score > highScore) highScore = score;
  falling=false;
}

void number(unsigned long value, int x, int y, int count, uint8_t colour) {
  for (int d=count-1; d>=0; d--) {
    const char *mask=digits[value%10]; value/=10;
    for (int r=0; r<5; r++)
      for (int c=0; c<3; c++)
        if ((mask[r]-'0') & (4>>c)) pixel(x+d*4+c,y+r,colour);
  }
}

void drawFrame(unsigned long now) {
  memset(pixels,0,sizeof(buffers[0]));
  // Animated cabinet lights frame the playing field.
  for(int y=0;y<32;y++) {
    uint8_t light = ((y + now / 120) % 8 < 3) ? 60 : DIM;
    pixel(9,y,light); pixel(30,y,light);
    if ((y + now / 250) % 11 == 0) pixel(3,y,15);
  }
  for(int y=0;y<ROWS;y++)
    for(int x=0;x<COLS;x++)
      if(board[y][x]) {
        uint8_t colour = board[y][x];
        if ((clearingRows & (1u << y)) && (now / 90) % 2) colour = WHITE;
        cell(10+x*2,1+y*2,colour);
      }
  if(falling) {
    // A dim landing shadow shows the automatic player's intended placement.
    int landing = pieceY;
    while (fits(active, pieceX, landing + 1)) landing++;
    for(int i=0;i<active.count;i++)
      pixel(10+2*(pieceX+active.x[i]),1+2*(landing+active.y[i]),21);
    for(int i=0;i<active.count;i++)
      cell(10+2*(pieceX+active.x[i]),1+2*(pieceY+active.y[i]),colours[type]);
  }
  if (gameOver && (now / 220) % 2)
    for (int x=10; x<30; x++) { pixel(x,14,15); pixel(x,17,15); }
  // Right panel: next piece, score, session high score and level.
  const char *labels[] = {"65555", "74717", "55755", "44447"}; // N S H L
  const int positions[] = {1, 9, 17, 25};
  for (int label=0; label<4; label++)
    for (int r=0; r<5; r++) for (int c=0; c<3; c++)
      if ((labels[label][r]-'0') & (4>>c))
        pixel(33+c, positions[label]+r, label == 2 ? 15 : 60);
  Piece preview = shapes[nextType];
  for (int i=0; i<preview.count; i++)
    pixel(41+preview.x[i], 2+preview.y[i], colours[nextType]);
  number(score % 100000, 40, 9, 5, WHITE);
  number(highScore % 100000, 40, 17, 5, 15);
  number(min(99UL, 1 + lines / 10), 40, 25, 2, 60);
  // Progress dots fill as the next level approaches.
  for (int i=0; i<10; i++) pixel(48+i, 30, i < (int)(lines % 10) ? 60 : DIM);
}

// UNO R4 Minima port 1 contains all six RGB signals and the clock.
// PCNTR3 sets pins with its lower 16 bits and clears pins with its upper 16 bits.
const uint32_t RGB_MASK = (1u << 5) | (1u << 4) | (1u << 3) |
                          (1u << 2) | (1u << 6) | (1u << 7);
const uint32_t CLOCK_MASK = 1u << 10;

// Map the two RGB pixels to hardware pins and clock them simultaneously.
void shiftPixels(uint8_t upper, uint8_t lower, int plane) {
  upper >>= plane;
  lower >>= plane;
  uint32_t data = ((upper & 1u) << 5) |
                  ((upper & 4u) << 2) |
                  ((upper & 16u) >> 1) |
                  ((lower & 1u) << 2) |
                  ((lower & 4u) << 4) |
                  ((lower & 16u) << 3);
  // Update the RGB pins without changing other outputs on the port.
  R_PORT1->PCNTR3 = data | ((RGB_MASK & ~data) << 16);
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = CLOCK_MASK;
  __NOP(); __NOP(); __NOP(); __NOP();
  R_PORT1->PCNTR3 = CLOCK_MASK << 16;
}

// The timer interrupt refreshes one row at a fixed interval, even while loop draws.
void scanRow(timer_callback_args_t *) {
  static uint8_t row = 0;
  static uint8_t slot = 0;
  int plane = slot == 0 ? 0 : 1; // High bit gets two slots.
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
  unsigned long now = millis();
  unsigned long level = 1 + lines / 10;
  unsigned long interval = level < 9 ? 110 - (level - 1) * 10 : 30;
  if (!frameReady && now - lastFrame >= interval) {
    lastFrame = now;
    updateGame(now);
    pixels = buffers[1 - front];
    drawFrame(now);
    __DMB();
    frameReady = true;
  }
}
