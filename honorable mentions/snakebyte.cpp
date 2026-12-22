// SnakeByte (CodinGame Winter Challenge 2026) — version A: Smitsimax (decoupled per-snake MCTS)
// with a bitboard simulator and gravity-aware apple distances.
#pragma GCC optimize("O3,unroll-loops,omit-frame-pointer,inline")
#include <bits/stdc++.h>
#pragma GCC target("avx2,bmi,bmi2,popcnt,lzcnt")
using namespace std;
typedef uint64_t u64;
typedef uint32_t u32;

#ifndef TIME_SCALE
#define TIME_SCALE 1.0
#endif

// ============================================================ params (tunable)
struct Params {
    double turnMs = 40.0 * TIME_SCALE;      // search budget per turn (ms, from first input read)
    double firstMs = 800.0 * TIME_SCALE;    // first turn budget
    float C = 0.40f;          // UCB exploration
    float gamma = 0.94f;      // per-step discount of material gains
    float T = 1.5f;           // sigmoid temperature (length units)
    float winBonus = 8.0f;    // terminal win/loss bonus
    float lossEps = 0.08f;    // tiebreak: penalty per lost segment (losses counter)
    float wOwn = 0.70f;       // apple ownership weight
    float wDist = 0.06f;      // nearest-apple distance weight (per snake)
    float distCap = 30.f;     // cap for nearest distance
    float wElev = 0.06f;      // elevation weight (per snake, head height above floor)
    float wPerSnake = 0.15f;  // per-snake own-growth shaping in backprop
    float wPSd = 0.0f;        // per-snake own nearest-apple distance shaping (fraction of wPerSnake scale)
    float growK = 0.3f;       // tanh slope for own growth
    int psDisc = 0;           // 1: per-snake growth is discounted over the rollout (prefers eating early)
    float wAlive = 0.0f;      // extra value per alive snake (beyond its length)
    int ownMode = 1;          // 0: count apples closer to us, 1: distance-weighted 1/(1+ownK*d)
    float ownK = 0.15f;
    int reuse = 0;            // 1: re-root each snake's tree on its actual move between turns
    float reuseDecay = 0.5f;  // visit-count scaling of reused statistics
    int depth0 = 3, depthStep = 220, depthMax = 14;
};
Params P;

// ============================================================ geometry
constexpr int XO = 10;   // column = x + XO
constexpr int YO = 32;   // bit    = y + YO
constexpr int NC = 64;
constexpr int MAXS = 8;
constexpr int RING = 128;
constexpr int DUP = 0, DRIGHT = 1, DDOWN = 2, DLEFT = 3;  // clockwise, opposite = d^2
const int DDX[4] = {0, 1, 0, -1};
const int DDY[4] = {-1, 0, 1, 0};
const int DCELL[4] = {-1, 64, 1, -64};
const char* DNAME[4] = {"UP", "RIGHT", "DOWN", "LEFT"};

int W, H, myId, SPP, NS;  // NS = total snakes = 2*SPP
u64 WALL[NC];
inline int cellOf(int x, int y) { return ((x + XO) << 6) | (y + YO); }
inline int cx(int c) { return (c >> 6) - XO; }
inline int cy(int c) { return (c & 63) - YO; }
inline bool inMap(int x, int y) { return x >= 0 && x < W && y >= 0 && y < H; }
inline bool isWall(int c) { return (WALL[c >> 6] >> (c & 63)) & 1; }

// ============================================================ state
struct Snake {
    uint16_t body[RING];
    uint8_t start, len, alive, owner;
    inline int head() const { return body[start]; }
    inline int part(int i) const { return body[(start + i) & (RING - 1)]; }
    inline int tail() const { return body[(start + len - 1) & (RING - 1)]; }
    inline int facing() const {
        int d = head() - part(1);
        return d == -1 ? DUP : d == 1 ? DDOWN : d == 64 ? DRIGHT : DLEFT;
    }
};

struct State {
    u64 occ[NC];
    u64 apl[NC];
    Snake sn[MAXS];
    u64 amask[2];       // remaining apples by index
    int16_t len[2];     // total length per player
    int16_t loss[2];
    int8_t nalive[2];
    int16_t napples;
    int16_t turn;       // absolute turns already played
    int8_t sup[MAXS];   // number of body parts directly above a wall or an apple
    bool over() const { return napples == 0 || nalive[0] == 0 || nalive[1] == 0 || turn >= 200; }
};

int appleIdxOfCell[64 * 64];   // -1 if none
int appleCell[128];
int nApplesInit = 0;

inline void setb(u64* b, int c) { b[c >> 6] |= 1ULL << (c & 63); }
inline void clrb(u64* b, int c) { b[c >> 6] &= ~(1ULL << (c & 63)); }
inline bool getb(const u64* b, int c) { return (b[c >> 6] >> (c & 63)) & 1; }

inline bool solidBelow(const State& s, int c) {
    int b = (c & 63) + 1;
    return b < 64 && (((WALL[c >> 6] | s.apl[c >> 6]) >> b) & 1);
}
inline int countSup(const State& s, const Snake& z) {
    int n = 0;
    for (int k = 0; k < z.len; k++) n += solidBelow(s, z.part(k));
    return n;
}
void recomputeSup(State& s) {
    for (int i = 0; i < NS; i++) s.sup[i] = s.sn[i].alive ? (int8_t)min(127, countSup(s, s.sn[i])) : 0;
}
// ------------------------------------------------------------ falls
// Returns: applies gravity to all snakes exactly as the referee does.
static void doFalls(State& s) {
    // fast pass: snakes supported by wall/apple (maintained incrementally)
    u32 airborne = 0;
    for (int i = 0; i < NS; i++) if (s.sn[i].alive && s.sup[i] <= 0) airborne |= 1u << i;
    if (!airborne) return;
    // grounded mask = occ minus airborne snakes
    u64 g[NC];
    memcpy(g, s.occ, sizeof g);
    for (u32 a = airborne; a; a &= a - 1) {
        Snake& z = s.sn[__builtin_ctz(a)];
        for (int k = 0; k < z.len; k++) clrb(g, z.part(k));
    }
    bool changed = true;
    while (changed && airborne) {
        changed = false;
        for (u32 a = airborne; a; a &= a - 1) {
            int i = __builtin_ctz(a);
            Snake& z = s.sn[i];
            bool sup = false;
            for (int k = 0; k < z.len; k++) {
                int c = z.part(k); int b = (c & 63) + 1;
                if (b < 64 && ((g[c >> 6] >> b) & 1)) { sup = true; break; }
            }
            if (sup) {
                airborne &= ~(1u << i);
                for (int k = 0; k < z.len; k++) setb(g, z.part(k));
                changed = true;
            }
        }
    }
    // remaining airborne snakes fall: land the one with min distance first
    while (airborne) {
        int best = -1, bestD = 1 << 30;
        for (u32 a = airborne; a; a &= a - 1) {
            int i = __builtin_ctz(a);
            Snake& z = s.sn[i];
            int dmin = 1 << 30;
            for (int k = 0; k < z.len; k++) {
                int c = z.part(k); int b = (c & 63) + 1;
                if (b >= 64) continue;
                u64 col = (WALL[c >> 6] | s.apl[c >> 6] | g[c >> 6]) >> b;
                if (col) { int d = __builtin_ctzll(col); if (d < dmin) dmin = d; }
            }
            if (dmin < bestD) { bestD = dmin; best = i; }
        }
        if (best < 0 || bestD >= (1 << 30)) {
            // nothing can ever support them: they fall out of the map
            for (u32 a = airborne; a; a &= a - 1) {
                int i = __builtin_ctz(a);
                Snake& z = s.sn[i];
                for (int k = 0; k < z.len; k++) clrb(s.occ, z.part(k));
                z.alive = 0; s.nalive[z.owner]--; s.len[z.owner] -= z.len;
            }
            return;
        }
        Snake& z = s.sn[best];
        for (int k = 0; k < z.len; k++) clrb(s.occ, z.part(k));
        for (int k = 0; k < z.len; k++) {
            uint16_t& c = z.body[(z.start + k) & (RING - 1)];
            c = (uint16_t)(c + bestD);
            setb(s.occ, c); setb(g, c);
        }
        s.sup[best] = (int8_t)min(127, countSup(s, z));
        airborne &= ~(1u << best);
        // landing may support others immediately (distance 0) - handled by loop
    }
}

// dirs[i] = desired direction for snake i (any value; backwards/unset -> facing)
static void step(State& s, const int* dirs) {
    s.turn++;
    int nh[MAXS]; bool eat[MAXS], col[MAXS];
    int L0[MAXS];
    for (int i = 0; i < NS; i++) {
        Snake& z = s.sn[i];
        if (!z.alive) continue;
        L0[i] = z.len;
        int f = z.facing();
        int d = dirs[i];
        if (d < 0 || d == (f ^ 2)) d = f;
        int h = z.head();
        int y = (h & 63), x = h >> 6;
        int ny = y + DDY[d], nx = x + DDX[d];
        if (ny < 0 || ny > 63 || nx < 0 || nx > 63) { nh[i] = -1; eat[i] = false; continue; }
        nh[i] = (nx << 6) | ny;
        eat[i] = getb(s.apl, nh[i]);
    }
    // out-of-frame snakes: treat as falling out (rare)
    for (int i = 0; i < NS; i++) {
        Snake& z = s.sn[i];
        if (!z.alive || nh[i] >= 0) continue;
        for (int k = 0; k < z.len; k++) clrb(s.occ, z.part(k));
        z.alive = 0; s.nalive[z.owner]--; s.len[z.owner] -= z.len;
    }
    // tails
    for (int i = 0; i < NS; i++) {
        Snake& z = s.sn[i];
        if (!z.alive || eat[i]) continue;
        int t = z.tail();
        clrb(s.occ, t);
        s.sup[i] -= solidBelow(s, t);
        z.len--;
    }
    // eats
    for (int i = 0; i < NS; i++) {
        if (!s.sn[i].alive || !eat[i]) continue;
        int c = nh[i];
        if (getb(s.apl, c)) {
            clrb(s.apl, c);
            // a body part resting on this apple loses that support
            int above = c - 1;
            if ((c & 63) > 0 && getb(s.occ, above)) {
                for (int j = 0; j < NS; j++) {
                    const Snake& q = s.sn[j];
                    if (!q.alive) continue;
                    bool hit = false;
                    for (int k = 0; k < q.len; k++) if (q.part(k) == above) { hit = true; break; }
                    if (hit) { s.sup[j]--; break; }
                }
            }
            int ai = appleIdxOfCell[c];
            s.amask[ai >> 6] &= ~(1ULL << (ai & 63));
            s.napples--;
        }
    }
    // collisions
    for (int i = 0; i < NS; i++) {
        if (!s.sn[i].alive) continue;
        int c = nh[i];
        bool hit = isWall(c) || getb(s.occ, c);
        if (!hit)
            for (int j = 0; j < NS; j++)
                if (j != i && s.sn[j].alive && nh[j] == c) { hit = true; break; }
        col[i] = hit;
    }
    for (int i = 0; i < NS; i++) {
        Snake& z = s.sn[i];
        if (!z.alive) continue;
        int o = z.owner;
        int lenAfter = z.len + 1;
        if (!col[i]) {
            z.start = (z.start - 1) & (RING - 1);
            z.body[z.start] = (uint16_t)nh[i];
            z.len++;
            setb(s.occ, nh[i]);
            s.sup[i] += solidBelow(s, nh[i]);
            s.len[o] += z.len - L0[i];
        } else if (lenAfter <= 3) {
            for (int k = 0; k < z.len; k++) clrb(s.occ, z.part(k));
            z.alive = 0; s.nalive[o]--;
            s.loss[o] += lenAfter;
            s.len[o] -= L0[i];
        } else {
            s.loss[o] += 1;
            s.len[o] += z.len - L0[i];
        }
    }
    doFalls(s);
}

// ============================================================ input
State root;
int myIdx[4], opIdx[4];
bool firstTurn = true;

void readInit() {
    cin >> myId >> W >> H; cin.ignore();
    memset(WALL, 0, sizeof WALL);
    for (int y = 0; y < H; y++) {
        string row; getline(cin, row);
        for (int x = 0; x < W; x++) if (row[x] == '#') WALL[x + XO] |= 1ULL << (y + YO);
    }
    cin >> SPP; cin.ignore();
    NS = 2 * SPP;
    for (int i = 0; i < SPP; i++) { cin >> myIdx[i]; cin.ignore(); }
    for (int i = 0; i < SPP; i++) { cin >> opIdx[i]; cin.ignore(); }
}

chrono::steady_clock::time_point turnStart;
inline double elapsedMs() { return chrono::duration<double, milli>(chrono::steady_clock::now() - turnStart).count(); }

// snake ids in the game: 0..SPP-1 player0, SPP..2SPP-1 player1. We keep the same indices.
bool readTurn(State& s) {
    int na;
    if (!(cin >> na)) return false;
    turnStart = chrono::steady_clock::now();
    cin.ignore();
    int prevTurn = firstTurn ? 0 : s.turn;
    memset(&s, 0, sizeof s);
    s.turn = prevTurn;
    vector<pair<int,int>> ap(na);
    for (int i = 0; i < na; i++) { cin >> ap[i].first >> ap[i].second; cin.ignore(); }
    if (firstTurn) {
        memset(appleIdxOfCell, -1, sizeof appleIdxOfCell);
        nApplesInit = min(na, 128);
        for (int i = 0; i < nApplesInit; i++) {
            int c = cellOf(ap[i].first, ap[i].second);
            appleIdxOfCell[c] = i; appleCell[i] = c;
        }
    }
    for (auto& a : ap) {
        int c = cellOf(a.first, a.second);
        int ai = appleIdxOfCell[c];
        if (ai < 0) continue;  // unknown apple (should not happen)
        setb(s.apl, c);
        s.amask[ai >> 6] |= 1ULL << (ai & 63);
        s.napples++;
    }
    int nb; cin >> nb; cin.ignore();
    for (int i = 0; i < nb; i++) {
        int id; string body; cin >> id >> body; cin.ignore();
        Snake& z = s.sn[id];
        z.alive = 1; z.owner = id >= SPP ? 1 : 0;
        z.start = 0; z.len = 0;
        size_t p = 0;
        while (p < body.size()) {
            size_t q = body.find(':', p); if (q == string::npos) q = body.size();
            int x, y; sscanf(body.c_str() + p, "%d,%d", &x, &y);
            if (x + XO < 0 || x + XO > 63 || y + YO < 0 || y + YO > 63) { z.alive = 0; }
            else z.body[z.len++] = (uint16_t)cellOf(x, y);
            p = q + 1;
        }
        if (!z.alive || z.len < 2) { z.alive = 0; continue; }
        for (int k = 0; k < z.len; k++) setb(s.occ, z.part(k));
        s.nalive[z.owner]++;
        s.len[z.owner] += z.len;
    }
    recomputeSup(s);
    return true;
}

// ============================================================ gravity-aware distances
// For apple a and budget index bi: dist[bi][r][cell][a]  (cell = compact in-map index)
const int NB = 6;
const int BUD[NB] = {2, 3, 4, 6, 9, 13};
int budIdxOfLen[256];
int RMAX = 14;  // r slots = BUD[bi]+1 <= 14
vector<uint8_t> DT;   // layout: ((bi*14 + r)*NCELL + ci)*APAD + a
int NCELL, APAD;
bool distDone[128][NB];
int ciOf[64 * 64];     // compact index or -1
int cellOfCi[64 * 64];
uint8_t supStatic[64 * 64];  // 1 if wall directly below (in map)
inline uint8_t& DTat(int bi, int r, int ci, int a) { return DT[((size_t)(bi * 14 + r) * NCELL + ci) * APAD + a]; }

void initDistTables() {
    NCELL = 0;
    memset(ciOf, -1, sizeof ciOf);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        int c = cellOf(x, y);
        if (isWall(c)) continue;
        ciOf[c] = NCELL; cellOfCi[NCELL] = c; NCELL++;
        supStatic[c] = (y + 1 < H && isWall(cellOf(x, y + 1))) ? 1 : 0;
    }
    APAD = (nApplesInit + 31) / 32 * 32; if (APAD == 0) APAD = 32;
    DT.assign((size_t)NB * 14 * NCELL * APAD, 255);
    memset(distDone, 0, sizeof distDone);
    for (int L = 0; L < 256; L++) {
        int b = max(0, L - 1), bi = 0;
        for (int k = 0; k < NB; k++) if (BUD[k] <= b) bi = k;
        budIdxOfLen[L] = bi;
    }
}

void computeDist(int a, int bi) {
    distDone[a][bi] = true;
    int B = BUD[bi];
    static vector<uint8_t> D; D.assign((size_t)(B + 1) * NCELL, 255);
    static vector<int> q; q.clear();
    auto push = [&](int ci, int r, int d) {
        uint8_t& v = D[(size_t)r * NCELL + ci];
        if (v != 255) return;
        v = (uint8_t)min(d, 254);
        q.push_back(r * 4096 + ci);
    };
    int A = appleCell[a];
    if (ciOf[A] < 0) return;
    for (int r = 0; r <= B; r++) push(ciOf[A], r, 0);
    size_t qh = 0;
    while (qh < q.size()) {
        int st = q[qh++];
        int r = st / 4096, ci = st % 4096;
        int m = cellOfCi[ci];
        int d = D[(size_t)r * NCELL + ci];
        int mx = cx(m), my = cy(m);
        if (supStatic[m]) {
            if (r != 0) continue;
            for (int dir = 0; dir < 4; dir++) {
                int px = mx - DDX[dir], py = my - DDY[dir];
                if (!inMap(px, py)) continue;
                int pc = cellOf(px, py); int pci = ciOf[pc];
                if (pci < 0) continue;
                for (int rr = 0; rr <= B; rr++) push(pci, rr, d + 1);
            }
            // fall predecessors: cells n above m in same column that would land on m
            for (int ny = my - 1; ny >= 0; ny--) {
                int n = cellOf(mx, ny);
                if (isWall(n) || supStatic[n]) break;
                // into n by LEFT/RIGHT/UP from c with r == B
                const int pd[3] = {DLEFT, DRIGHT, DUP};
                for (int t = 0; t < 3; t++) {
                    int dir = pd[t];
                    int px = mx - DDX[dir], py = ny - DDY[dir];
                    if (!inMap(px, py)) continue;
                    int pci = ciOf[cellOf(px, py)];
                    if (pci < 0) continue;
                    push(pci, B, d + 1);
                }
            }
        } else {
            // down move into m from above, keeps r
            if (my - 1 >= 0) { int pci = ciOf[cellOf(mx, my - 1)]; if (pci >= 0) push(pci, r, d + 1); }
            if (r >= 1) {
                const int pd[3] = {DLEFT, DRIGHT, DUP};
                for (int t = 0; t < 3; t++) {
                    int dir = pd[t];
                    int px = mx - DDX[dir], py = my - DDY[dir];
                    if (!inMap(px, py)) continue;
                    int pci = ciOf[cellOf(px, py)];
                    if (pci < 0) continue;
                    push(pci, r - 1, d + 1);
                }
            }
        }
    }
    for (int r = 0; r <= B; r++)
        for (int ci = 0; ci < NCELL; ci++) DTat(bi, r, ci, a) = D[(size_t)r * NCELL + ci];
}

void computeAllDist(const State& s) {
    for (int bi = 0; bi < NB; bi++)
        for (int a = 0; a < nApplesInit; a++)
            if (((s.amask[a >> 6] >> (a & 63)) & 1) && !distDone[a][bi]) computeDist(a, bi);
}
void ensureDistForRoot(const State& s) {
    // make sure tables exist for all remaining apples for budgets of current lengths (and +1 growth)
    for (int i = 0; i < NS; i++) {
        const Snake& z = s.sn[i];
        if (!z.alive) continue;
        for (int dl = 0; dl <= 2; dl++) {
            int bi = budIdxOfLen[min(255, z.len + dl)];
            for (int a = 0; a < nApplesInit; a++)
                if (((s.amask[a >> 6] >> (a & 63)) & 1) && !distDone[a][bi]) computeDist(a, bi);
        }
    }
}

// ============================================================ evaluation
float sigm(float x) { return 1.f / (1.f + expf(-x)); }

// head run: number of leading parts not supported (static walls), capped
inline int headRun(const Snake& z, int B) {
    int r = 0;
    for (int k = 0; k < z.len && r < B; k++) {
        if (supStatic[z.part(k)]) return r;
        r++;
    }
    return min(r, B);
}

float snakeDist[MAXS];
float potential(const State& s) {
    // apple distances
    uint8_t best[2][128];
    memset(best, 255, sizeof best);
    float distTerm[2] = {0, 0}, elev[2] = {0, 0};
    for (int i = 0; i < NS; i++) {
        const Snake& z = s.sn[i];
        if (!z.alive) continue;
        int o = z.owner;
        int h = z.head();
        int hx = cx(h), hy = cy(h);
        elev[o] += (float)(H - 1 - min(max(hy, 0), H - 1));
        int ci = ciOf[h];
        if (ci < 0 || !inMap(hx, hy)) { distTerm[o] += P.distCap; snakeDist[i] = P.distCap; continue; }
        int bi = budIdxOfLen[min(255, (int)z.len)];
        int r = headRun(z, BUD[bi]);
        const uint8_t* row = &DT[((size_t)(bi * 14 + r) * NCELL + ci) * APAD];
        int dmin = 255;
        uint8_t* bo = best[o];
        for (int w = 0; w < 2; w++) {
            u64 m = s.amask[w];
            while (m) {
                int a = (w << 6) | __builtin_ctzll(m); m &= m - 1;
                int d = row[a];
                if (d < bo[a]) bo[a] = (uint8_t)d;
                if (d < dmin) dmin = d;
            }
        }
        distTerm[o] += min((float)dmin, P.distCap);
        snakeDist[i] = min((float)dmin, P.distCap);
    }
    float own = 0;
    for (int w = 0; w < 2; w++) {
        u64 m = s.amask[w];
        while (m) {
            int a = (w << 6) | __builtin_ctzll(m); m &= m - 1;
            int d0 = best[0][a], d1 = best[1][a];
            if (P.ownMode == 0) { if (d0 < d1) own += 1.f; else if (d1 < d0) own -= 1.f; }
            else { if (d0 < d1) own += 1.f / (1.f + P.ownK * d0); else if (d1 < d0) own -= 1.f / (1.f + P.ownK * d1); }
        }
    }
    float v = P.wOwn * own - P.wDist * (distTerm[0] - distTerm[1]) + P.wElev * (elev[0] - elev[1]);
    return v;
}

// ============================================================ Smitsimax
struct Node { float w; int n; int child; };  // child: first of 4 consecutive children
struct Tree {
    vector<Node> nodes;
    void reset() { nodes.clear(); nodes.push_back({0.f, 0, -1}); }
    int expand(int ni) {
        int c = (int)nodes.size();
        for (int k = 0; k < 4; k++) nodes.push_back({0.f, 0, -1});
        nodes[ni].child = c;
        return c;
    }
};
Tree trees[MAXS];
u64 rngState = 0x9E3779B97F4A7C15ULL;
inline u32 rnd() { rngState ^= rngState << 7; rngState ^= rngState >> 9; return (u32)rngState; }

float rsqrtTab[1 << 16];
struct RsqrtInit { RsqrtInit() { for (int i = 1; i < (1 << 16); i++) rsqrtTab[i] = 1.f / sqrtf((float)i); rsqrtTab[0] = 0; } } rsqrtInit;
int selectMove(Tree& t, int ni, const State& s, int si, float logN) {
    if (t.nodes[ni].child < 0) t.expand(ni);
    int c0 = t.nodes[ni].child;
    const Snake& z = s.sn[si];
    int f = z.facing();
    int h = z.head();
    int tl = z.tail();
    float bestS = -1e30f; int bestD = f;
    const float cl = P.C * sqrtf(logN);
    for (int d = 0; d < 4; d++) {
        if (d == (f ^ 2)) continue;
        const Node& ch = t.nodes[c0 + d];
        float sc;
        if (ch.n == 0) {
            int x = (h >> 6) + DDX[d], y = (h & 63) + DDY[d];
            float fpu = 0.02f;
            if (x >= 0 && x < 64 && y >= 0 && y < 64) {
                int c = (x << 6) | y;
                bool bad = isWall(c) || (getb(s.occ, c) && c != tl);
                int rx = x - XO;
                if (!bad) fpu = (rx < 0 || rx >= W) ? 0.6f : 2.0f;
            }
            sc = fpu + (rnd() & 1023) * 1e-5f;
        } else {
            float rs = ch.n < (1 << 16) ? rsqrtTab[ch.n] : 1.f / sqrtf((float)ch.n);
            sc = ch.w * (rs * rs) + cl * rs;
        }
        if (sc > bestS) { bestS = sc; bestD = d; }
    }
    return bestD;
}

// ---- tree reuse between turns
static void copyInto(const vector<Node>& src, vector<Node>& dst, int oi, int di, float decay) {
    const Node& o = src[oi];
    Node nn = o;
    if (o.n > 0) { int n2 = max(1, (int)lroundf(o.n * decay)); nn.w = o.w / o.n * n2; nn.n = n2; }
    nn.child = -1;
    dst[di] = nn;
    if (o.child >= 0) {
        int c = (int)dst.size();
        for (int k = 0; k < 4; k++) dst.push_back({0.f, 0, -1});
        dst[di].child = c;
        for (int k = 0; k < 4; k++) {
            const Node& oc = src[o.child + k];
            if (oc.n == 0 && oc.child < 0) continue;
            copyInto(src, dst, o.child + k, c + k, decay);
        }
    }
}
vector<Node> tmpNodes;
bool treeValid[MAXS];
State prevRoot;
bool havePrev = false;
void rerootTrees(const State& nr) {
    for (int i = 0; i < NS; i++) {
        treeValid[i] = false;
        if (!P.reuse || !havePrev) continue;
        const Snake& a = prevRoot.sn[i]; const Snake& b = nr.sn[i];
        Tree& t = trees[i];
        if (!a.alive || !b.alive || t.nodes.empty() || t.nodes[0].child < 0) continue;
        if (b.len < a.len || b.len > a.len + 1) continue;
        int mv = b.facing();
        if (mv == (a.facing() ^ 2)) continue;
        if (cx(b.head()) - cx(a.head()) != DDX[mv]) continue;
        int ci = t.nodes[0].child + mv;
        if (t.nodes[ci].n == 0) continue;
        tmpNodes.clear();
        tmpNodes.push_back({0.f, 0, -1});
        copyInto(t.nodes, tmpNodes, ci, 0, P.reuseDecay);
        t.nodes.swap(tmpNodes);
        treeValid[i] = true;
    }
}

int iterationsDone = 0;
int lastDepth = 0;

void search(const State& rootS, double budgetMs, int* outDir) {
    for (int i = 0; i < NS; i++) if (!treeValid[i]) trees[i].reset();
    int it = 0;
    int path[MAXS][32];
    int plen[MAXS];
    int dirs[MAXS];
    State st;
    float logTab[1];
    (void)logTab;
    while (true) {
        if ((it & 15) == 0 && elapsedMs() > budgetMs) break;
        int depthLimit = min(P.depthMax, P.depth0 + it / P.depthStep);
        lastDepth = depthLimit;
        memcpy(&st, &rootS, sizeof st);
        int cur[MAXS];
        for (int i = 0; i < NS; i++) { cur[i] = 0; plen[i] = 0; }
        float acc = 0.f, disc = 1.f;
        float own0 = 0.f;
        int startLen[MAXS];
        float psAcc[MAXS];
        for (int i = 0; i < NS; i++) { startLen[i] = st.sn[i].alive ? st.sn[i].len : 0; psAcc[i] = 0.f; }
        int d = 0;
        bool terminal = false;
        for (; d < depthLimit; d++) {
            int alive = 0;
            for (int i = 0; i < NS; i++) {
                if (!st.sn[i].alive) { dirs[i] = -1; continue; }
                alive |= 1 << i;
                Tree& t = trees[i];
                int ni = cur[i];
                float logN = logf((float)t.nodes[ni].n + 1.f);
                int mv = selectMove(t, ni, st, i, logN);
                dirs[i] = mv;
                path[i][plen[i]++] = ni;
            }
            int m0 = st.len[0] - st.len[1];
            int l0 = st.loss[0] - st.loss[1];
            int a0 = st.nalive[0] - st.nalive[1];
            int pl[MAXS];
            if (P.psDisc) for (int i = 0; i < NS; i++) pl[i] = st.sn[i].alive ? st.sn[i].len : 0;
            step(st, dirs);
            if (P.psDisc) for (int i = 0; i < NS; i++) if (alive >> i & 1) {
                int nl = st.sn[i].alive ? st.sn[i].len : -3;
                psAcc[i] += disc * (float)(nl - pl[i]);
            }
            int m1 = st.len[0] - st.len[1];
            int l1 = st.loss[0] - st.loss[1];
            int a1 = st.nalive[0] - st.nalive[1];
            acc += disc * ((float)(m1 - m0) - P.lossEps * (float)(l1 - l0) + P.wAlive * (float)(a1 - a0));
            disc *= P.gamma;
            for (int i = 0; i < NS; i++) {
                if (!(alive >> i & 1)) continue;
                Tree& t = trees[i];
                cur[i] = t.nodes[cur[i]].child + dirs[i];
            }
            if (st.over()) { terminal = true; d++; break; }
        }
        float V;
        for (int i = 0; i < NS; i++) snakeDist[i] = 0.f;
        if (terminal) {
            int s0 = st.len[0], s1 = st.len[1];
            int res = s0 > s1 ? 1 : s0 < s1 ? -1 : (st.loss[0] < st.loss[1] ? 1 : st.loss[0] > st.loss[1] ? -1 : 0);
            V = acc + P.winBonus * res;
        } else {
            V = acc + disc * potential(st);
        }
        float v0 = sigm(V / P.T);
        for (int i = 0; i < NS; i++) {
            if (plen[i] == 0) continue;
            Tree& t = trees[i];
            float v = rootS.sn[i].owner == 0 ? v0 : 1.f - v0;
            // per-snake shaping: own growth / death
            if (P.wPerSnake > 0) {
                float gl = P.psDisc ? psAcc[i] : (float)((st.sn[i].alive ? st.sn[i].len : -3) - startLen[i]);
                v += P.wPerSnake * (tanhf(P.growK * gl) - P.wPSd * snakeDist[i] / P.distCap);
            }
            // update the chosen children along the path: child of path[k] in direction taken = path[k+1] (or cur at end)
            for (int k = 0; k < plen[i]; k++) {
                int childNode = (k + 1 < plen[i]) ? path[i][k + 1] : cur[i];
                Node& ch = t.nodes[childNode];
                ch.n++; ch.w += v;
                t.nodes[path[i][k]].n += (k == 0);  // root visits
            }
        }
        it++;
    }
    iterationsDone = it;
    for (int k = 0; k < SPP; k++) {
        int i = myIdx[k];
        outDir[i] = -1;
        if (!rootS.sn[i].alive) continue;
        Tree& t = trees[i];
        int c0 = t.nodes[0].child;
        int f = rootS.sn[i].facing();
        int best = f, bn = -1; float bq = -1;
        if (c0 >= 0)
            for (int d = 0; d < 4; d++) {
                if (d == (f ^ 2)) continue;
                const Node& ch = t.nodes[c0 + d];
                float q = ch.n ? ch.w / ch.n : 0;
                if (ch.n > bn || (ch.n == bn && q > bq)) { bn = ch.n; bq = q; best = d; }
            }
        outDir[i] = best;
    }
}

// ============================================================ main
void parseArgs(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        size_t e = a.find('=');
        if (e == string::npos) continue;
        string k = a.substr(0, e); double v = atof(a.c_str() + e + 1);
        if (k == "turnMs") P.turnMs = v; else if (k == "firstMs") P.firstMs = v;
        else if (k == "C") P.C = v; else if (k == "gamma") P.gamma = v; else if (k == "T") P.T = v;
        else if (k == "winBonus") P.winBonus = v; else if (k == "lossEps") P.lossEps = v;
        else if (k == "wOwn") P.wOwn = v; else if (k == "wDist") P.wDist = v; else if (k == "distCap") P.distCap = v;
        else if (k == "wElev") P.wElev = v; else if (k == "wPerSnake") P.wPerSnake = v;
        else if (k == "wPSd") P.wPSd = v; else if (k == "growK") P.growK = v;
        else if (k == "psDisc") P.psDisc = (int)v;
        else if (k == "reuse") P.reuse = (int)v; else if (k == "reuseDecay") P.reuseDecay = v;
        else if (k == "wAlive") P.wAlive = v; else if (k == "ownMode") P.ownMode = (int)v; else if (k == "ownK") P.ownK = v;
        else if (k == "depth0") P.depth0 = (int)v; else if (k == "depthStep") P.depthStep = (int)v; else if (k == "depthMax") P.depthMax = (int)v;
        else if (k == "ts") { P.turnMs *= v; P.firstMs *= v; }
        else cerr << "unknown param " << k << endl;
    }
}

#ifndef HARNESS
int main(int argc, char** argv) {
    parseArgs(argc, argv);
    ios::sync_with_stdio(false);
    readInit();
    for (int i = 0; i < MAXS; i++) trees[i].nodes.reserve(1 << 20);
    while (true) {
        if (!readTurn(root)) break;
        if (firstTurn) { initDistTables(); computeAllDist(root); cerr << "dist tables ms=" << elapsedMs() << endl; }
        double budget = firstTurn ? P.firstMs : P.turnMs;
        int dirs[MAXS];
        rerootTrees(root);
        search(root, budget, dirs);
        prevRoot = root; havePrev = true;
        string out;
        for (int k = 0; k < SPP; k++) {
            int i = myIdx[k];
            if (!root.sn[i].alive) continue;
            if (!out.empty()) out += ";";
            out += to_string(i) + " " + DNAME[dirs[i]];
        }
        if (out.empty()) out = "WAIT";
        cout << out << endl;
        cerr << "t=" << root.turn << " it=" << iterationsDone << " depth=" << lastDepth << " ms=" << elapsedMs() << endl;
        firstTurn = false;
        root.turn++;
    }
}
#endif