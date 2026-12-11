// Snake Game: all game rules AND all board drawing are written in C++.
// C++ paints into a pixel buffer; JavaScript only copies it to the screen.
#include <stdint.h>

#ifdef __EMSCRIPTEN__
  #include <emscripten/emscripten.h>
  #define API extern "C" EMSCRIPTEN_KEEPALIVE   // visible to JavaScript
#else
  #define API extern "C"
#endif

// ---------- Settings (try changing these!) ----------
constexpr int   COLS = 18, ROWS = 18;     // board size in cells
constexpr int   CELL = 36;                // pixels per cell
constexpr int   W = COLS * CELL, H = ROWS * CELL;
constexpr int   MAX_LEN = COLS * ROWS;
constexpr float START_DELAY = 0.170f;     // seconds per move at the start
constexpr float MIN_DELAY   = 0.080f;     // fastest speed
constexpr float SPEED_UP    = 0.003f;     // faster after each food

// ---------- Types ----------
struct Cell  { int x, y; };
struct Point { float x, y; };
struct Color { int r, g, b; };

enum State { MENU = 0, PLAYING = 1, PAUSED = 2, GAME_OVER = 3, WON = 4 };
enum Dir   { UP = 0, RIGHT = 1, DOWN = 2, LEFT = 3 };

const int DX[4] = { 0, 1, 0, -1 };
const int DY[4] = { -1, 0, 1, 0 };

// ---------- Small helpers ----------
static float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }
// Smooth 0 -> 1 -> 0 wave with a period of 1 (used for animation)
static float wave(float t) {
    t -= (int)t;
    float u = t < 0.5f ? t * 2 : 2 - t * 2;
    return u * u * (3 - 2 * u);
}
static Color mix(Color a, Color b, float t) {
    return { (int)lerp(a.r, b.r, t), (int)lerp(a.g, b.g, t), (int)lerp(a.b, b.b, t) };
}
static Point centre(Cell c) { return { (c.x + 0.5f) * CELL, (c.y + 0.5f) * CELL }; }
static Point between(Cell a, Cell b, float t) {
    Point p = centre(a), q = centre(b);
    return { lerp(p.x, q.x, t), lerp(p.y, q.y, t) };
}

// ---------- Drawing ----------
static uint32_t frame[W * H];

static void blend(int x, int y, Color c, float alpha) {
    if (x < 0 || y < 0 || x >= W || y >= H || alpha <= 0) return;
    uint32_t old = frame[y * W + x];
    int a = (int)(clamp01(alpha) * 256);
    int r = old & 255, g = (old >> 8) & 255, b = (old >> 16) & 255;
    r += ((c.r - r) * a) >> 8;
    g += ((c.g - g) * a) >> 8;
    b += ((c.b - b) * a) >> 8;
    frame[y * W + x] = 0xFF000000u | (b << 16) | (g << 8) | r;
}

// A thick line with round ends and smooth edges. If a == b it is a circle.
static void capsule(Point a, Point b, float radius, Color c, float alpha = 1) {
    int x0 = (int)((a.x < b.x ? a.x : b.x) - radius - 1);
    int x1 = (int)((a.x > b.x ? a.x : b.x) + radius + 1);
    int y0 = (int)((a.y < b.y ? a.y : b.y) - radius - 1);
    int y1 = (int)((a.y > b.y ? a.y : b.y) + radius + 1);
    float vx = b.x - a.x, vy = b.y - a.y, len2 = vx * vx + vy * vy;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f - a.x, py = y + 0.5f - a.y;
            float t = len2 > 0 ? clamp01((px * vx + py * vy) / len2) : 0;
            float ex = px - vx * t, ey = py - vy * t;
            float dist = __builtin_sqrtf(ex * ex + ey * ey);
            blend(x, y, c, clamp01(radius - dist + 0.5f) * alpha);
        }
    }
}
static void circle(Point p, float radius, Color c, float alpha = 1) {
    capsule(p, p, radius, c, alpha);
}

// ---------- The game ----------
struct Particle { float x, y, vx, vy, life; };

struct Game {
    Cell  body[MAX_LEN];      // body[0] is the head
    Cell  oldTail;            // where the tail was before the last move
    Cell  food;
    int   length = 3;
    int   dir = RIGHT;
    int   queue[2];           // buffered turns, so quick swipes are not lost
    int   queued = 0;
    int   score = 0, best = 0;
    State state = MENU;
    float timer = 0, delay = START_DELAY, clock = 0, flash = 0;
    uint32_t seed = 1;
    Particle particles[16];

    int random(int n) {       // xorshift random number generator
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        return (int)(seed % (uint32_t)n);
    }

    void reset() {
        length = 3; dir = RIGHT; queued = 0; score = 0;
        timer = 0; delay = START_DELAY; flash = 0;
        for (int i = 0; i < length; i++) body[i] = { COLS / 2 - i, ROWS / 2 };
        oldTail = body[length - 1];
        for (Particle& p : particles) p.life = 0;
        placeFood();
    }

    bool onSnake(Cell c) const {
        for (int i = 0; i < length; i++)
            if (body[i].x == c.x && body[i].y == c.y) return true;
        return false;
    }

    void placeFood() {        // pick a random EMPTY cell
        int freeCells = MAX_LEN - length;
        if (freeCells <= 0) return;
        int pick = random(freeCells);
        for (int y = 0; y < ROWS; y++)
            for (int x = 0; x < COLS; x++)
                if (!onSnake({ x, y }) && pick-- == 0) { food = { x, y }; return; }
    }

    void turn(int d) {
        if (state != PLAYING || d < 0 || d > 3 || queued >= 2) return;
        int last = queued ? queue[queued - 1] : dir;
        if (d == last || d == (last + 2) % 4) return;   // no reversing
        queue[queued++] = d;
    }

    void die() {
        state = GAME_OVER;
        flash = 1;
        timer = delay;        // freeze the picture fully on the last position
    }

    void burst(Point at) {
        const float vx[8] = { 1, .7f, 0, -.7f, -1, -.7f, 0, .7f };
        const float vy[8] = { 0, .7f, 1, .7f, 0, -.7f, -1, -.7f };
        for (int i = 0; i < 16; i++) {
            float speed = i < 8 ? 130.0f : 75.0f;
            particles[i] = { at.x, at.y, vx[i % 8] * speed, vy[i % 8] * speed, 1 };
        }
    }

    void step() {             // move the snake by one cell
        if (queued) {
            dir = queue[0];
            queue[0] = queue[1];
            queued--;
        }
        Cell head = { body[0].x + DX[dir], body[0].y + DY[dir] };
        if (head.x < 0 || head.y < 0 || head.x >= COLS || head.y >= ROWS) { die(); return; }

        bool eating = head.x == food.x && head.y == food.y;
        // The tail moves away this turn (unless we grow), so it is safe to enter
        int solid = eating ? length : length - 1;
        for (int i = 0; i < solid; i++)
            if (body[i].x == head.x && body[i].y == head.y) { die(); return; }

        Cell tail = body[length - 1];
        if (eating) length++;
        for (int i = length - 1; i > 0; i--) body[i] = body[i - 1];
        body[0] = head;
        oldTail = tail;

        if (eating) {
            score += 10;
            if (score > best) best = score;
            delay -= SPEED_UP;
            if (delay < MIN_DELAY) delay = MIN_DELAY;
            burst(centre(food));
            if (length == MAX_LEN) { state = WON; timer = delay; return; }
            placeFood();
        }
    }

    void update(float dt) {
        if (dt > 0.1f) dt = 0.1f;          // avoid jumps after lag
        if (state == PAUSED) return;
        clock += dt;
        flash = clamp01(flash - dt * 2);
        for (Particle& p : particles) {
            if (p.life <= 0) continue;
            p.x += p.vx * dt; p.y += p.vy * dt; p.life -= dt * 2;
        }
        if (state != PLAYING) return;
        timer += dt;
        while (state == PLAYING && timer >= delay) {
            timer -= delay;
            step();
        }
    }

    void drawBoard() {
        const Color a = { 16, 22, 34 }, b = { 20, 28, 42 }, line = { 38, 50, 72 };
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                Color c = ((x / CELL + y / CELL) & 1) ? a : b;
                if (x % CELL == 0 || y % CELL == 0) c = line;
                frame[y * W + x] = 0xFF000000u | (c.b << 16) | (c.g << 8) | c.r;
            }
    }

    void drawFood() {
        Point p = centre(food);
        float pulse = wave(clock * 1.2f);
        circle(p, CELL * (0.62f + 0.12f * pulse), { 255, 60, 80 }, 0.16f);   // glow
        circle(p, CELL * (0.35f + 0.04f * pulse), { 239, 55, 70 });
        circle({ p.x - CELL * .11f, p.y - CELL * .12f }, CELL * .09f, { 255, 190, 190 });
        capsule({ p.x + 2, p.y - CELL * .34f }, { p.x + CELL * .2f, p.y - CELL * .48f },
                CELL * .07f, { 130, 220, 90 });
    }

    void drawSnake() {
        float t = clamp01(timer / delay);   // progress towards the next cell
        const Color bright = { 74, 232, 120 }, deep = { 18, 140, 82 };

        Point head = between(body[1], body[0], t);
        Point tail = between(oldTail, body[length - 1], t);

        // Draw from the tail to the head so the head stays on top
        for (int i = length - 1; i > 0; i--) {
            Point from = (i == length - 1) ? tail : centre(body[i]);
            Point to   = (i == 1) ? centre(body[1]) : centre(body[i - 1]);
            float k = (float)i / length;
            float radius = CELL * (0.42f - 0.13f * k);
            Color c = mix(bright, deep, k);
            c = mix(c, { 190, 255, 170 }, 0.25f * wave(clock * 1.5f - i * 0.12f));
            if (i == length - 1) capsule(tail, centre(body[i]), radius, c);
            capsule(from, to, radius, c);
        }
        capsule(centre(body[1]), head, CELL * 0.42f, bright);

        float fx = (float)DX[dir], fy = (float)DY[dir];   // forward
        float sx = -fy, sy = fx;                          // sideways

        // Flicking tongue
        if (state != GAME_OVER && wave(clock * 0.9f) > 0.8f) {
            Point tip = { head.x + fx * CELL * .8f, head.y + fy * CELL * .8f };
            capsule(head, tip, 2.0f, { 255, 80, 110 });
        }
        circle(head, CELL * 0.47f, bright);
        for (int side = -1; side <= 1; side += 2) {       // two eyes
            Point eye = { head.x + fx * CELL * .12f + sx * side * CELL * .2f,
                          head.y + fy * CELL * .12f + sy * side * CELL * .2f };
            circle(eye, CELL * .13f, { 245, 255, 250 });
            circle({ eye.x + fx * 2, eye.y + fy * 2 }, CELL * .07f, { 10, 20, 30 });
        }
    }

    void render() {
        drawBoard();
        if (state != WON) drawFood();
        drawSnake();
        for (const Particle& p : particles)
            if (p.life > 0) circle({ p.x, p.y }, 5 * p.life, { 255, 150, 90 }, p.life);
        if (flash > 0)
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) blend(x, y, { 255, 40, 60 }, flash * 0.35f);
    }
};

static Game game;

// ---------- Functions that JavaScript can call ----------
API void init(uint32_t seed)  { game.seed = seed ? seed : 1; game.reset(); }
API void start_game()         { game.reset(); game.state = PLAYING; }
API void go_menu()            { game.reset(); game.state = MENU; }
API void set_direction(int d) { game.turn(d); }
API void toggle_pause() {
    if (game.state == PLAYING)     game.state = PAUSED;
    else if (game.state == PAUSED) game.state = PLAYING;
}
API void update(float dt)     { game.update(dt); }
API void render()             { game.render(); }
API const uint32_t* pixels()  { return frame; }
API int board_width()         { return W; }
API int board_height()        { return H; }
API int get_state()           { return game.state; }
API int get_score()           { return game.score; }
API int get_best()            { return game.best; }
API void set_best(int b)      { game.best = b > 0 ? b : 0; }
