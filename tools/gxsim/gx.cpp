// A small software stand-in for the Wii's GX, for the interface's drawing only:
// textured and plain quads, bilinear or nearest filtering, alpha blending, 640x480.
#include <gccore.h>
#include <math.h>
#include <vector>
#include <sys/time.h>
static float fb[480][720][3]; int simW = 640;           // pixels across: 640, or 720 for the screensaver's screen
static Mtx pos = {{1,0,0,0},{0,1,0,0},{0,0,1,0}};
float simRight = 854, simBottom = 480;        // what the projection maps onto the 640x480 pixels
static GXTexObj tex; static bool texOn = false; static int tev = GX_PASSCLR;
struct V { float x, y, r, g, b, a, s, t; };
static std::vector<V> vs; static int prim;
extern "C" {
void sim_clear(float r, float g, float b) { for (auto &row : fb) for (auto &p : row) { p[0] = r; p[1] = g; p[2] = b; } }
void sim_save(const char *path) { FILE *o = fopen(path, "wb"); fprintf(o, "P6 %d 480 255\n", simW); for (auto &row : fb) for (int i = 0; i < simW; i++) for (float c : row[i]) fputc(c < 0 ? 0 : c > 255 ? 255 : (int)(c + 0.5f), o); fclose(o); }
void sim_px(int x, int y, float *o) { for (int k = 0; k < 3; k++) o[k] = (x < 0 || x >= simW || y < 0 || y >= 480) ? -1 : fb[y][x][k]; }
extern int simFrame __attribute__((weak)); u64 gettime(void) { if (getenv("PCM") && &simFrame) return 1000000ull + simFrame * 16667ull; struct timeval tv; gettimeofday(&tv, 0); return tv.tv_sec * 1000000ull + tv.tv_usec; }
u32 diff_usec(u64 a, u64 b) { return (u32)(b - a); }
void guMtxIdentity(Mtx m) { memset(m, 0, sizeof(Mtx)); m[0][0] = m[1][1] = m[2][2] = 1; }
void guMtxConcat(Mtx a, Mtx b, Mtx ab) { Mtx r; for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) r[i][j] = a[i][0]*b[0][j] + a[i][1]*b[1][j] + a[i][2]*b[2][j] + (j == 3 ? a[i][3] : 0); memcpy(ab, r, sizeof r); }
void guMtxScaleApply(Mtx s, Mtx d, f32 x, f32 y, f32 z) { f32 k[3] = {x, y, z}; Mtx r; for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) r[i][j] = s[i][j] * k[i]; memcpy(d, r, sizeof r); }
void guMtxTransApply(Mtx s, Mtx d, f32 x, f32 y, f32 z) { Mtx r; memcpy(r, s, sizeof r); r[0][3] += x; r[1][3] += y; r[2][3] += z; memcpy(d, r, sizeof r); }
void guMtxRotAxisDeg(Mtx m, guVector *, f32 deg) { float a = deg * M_PI / 180, c = cosf(a), s = sinf(a); guMtxIdentity(m); m[0][0] = c; m[0][1] = -s; m[1][0] = s; m[1][1] = c; }
void GX_LoadPosMtxImm(Mtx m, u32) { memcpy(pos, m, sizeof(Mtx)); }
void GX_InitTexObj(GXTexObj *o, void *img, u16 w, u16 h, u8 fmt, u8, u8, u8) { o->data = img; o->w = w; o->h = h; o->fmt = fmt; o->near = 0; }
void GX_InitTexObjFilterMode(GXTexObj *o, u8 minf, u8) { o->near = (minf == GX_NEAR); }
void GX_LoadTexObj(GXTexObj *o, u8) { tex = *o; }
void GX_InvalidateTexAll(void) {}
static bool pure; void GX_SetTevOp(u8, u8 mode) { tev = mode; pure = false; }
void GX_SetTevColorIn(u8, u8, u8, u8, u8) { pure = true; } // (only used for: the colour as it is)
void GX_SetVtxDesc(u8 attr, u8 type) { if (attr == GX_VA_TEX0) texOn = (type != GX_NONE); }
void GX_SetVtxAttrFmt(u8, u32, u32, u32, u32) {}
void GX_Begin(u8 p, u8, u16) { prim = p; vs.clear(); }
void GX_Position3f32(f32 x, f32 y, f32 z) { V v = {}; v.x = (pos[0][0]*x + pos[0][1]*y + pos[0][2]*z + pos[0][3]) * simW / simRight + 1/24.f; v.y = (pos[1][0]*x + pos[1][1]*y + pos[1][2]*z + pos[1][3]) * 480 / simBottom + 1/24.f; vs.push_back(v); }
void GX_Position2f32(f32 x, f32 y) { GX_Position3f32(x, y, 0); }
void GX_Position2s16(s16 x, s16 y) { GX_Position3f32(x, y, 0); }
void GX_Color4u8(u8 r, u8 g, u8 b, u8 a) { V &v = vs.back(); v.r = r; v.g = g; v.b = b; v.a = a; }
void GX_TexCoord2f32(f32 s, f32 t) { V &v = vs.back(); v.s = s; v.t = t; }
static inline void texel(int x, int y, float *o) {
	if (x < 0) x = 0; if (y < 0) y = 0; if (x >= tex.w) x = tex.w - 1; if (y >= tex.h) y = tex.h - 1;
	const u8 *d = (const u8 *)tex.data;
	if (tex.fmt == GX_TF_I8) { o[0] = o[1] = o[2] = o[3] = d[(((y >> 2) * (tex.w >> 3) + (x >> 3)) << 5) + ((y & 3) << 3) + (x & 7)]; return; }
	u32 at = (((y >> 2) << 4) * tex.w) + ((x >> 2) << 6) + ((((y & 3) << 2) + (x & 3)) << 1);
	o[3] = d[at]; o[0] = d[at+1]; o[1] = d[at+32]; o[2] = d[at+33]; }
static void sample(float s, float t, float *o) {
	float u = s * tex.w, v = t * tex.h;
	if (tex.near) { texel((int)floorf(u), (int)floorf(v), o); return; }
	u -= 0.5f; v -= 0.5f; int x = (int)floorf(u), y = (int)floorf(v); float fx = u - x, fy = v - y, a[4], b[4], c[4], d[4];
	texel(x, y, a); texel(x+1, y, b); texel(x, y+1, c); texel(x+1, y+1, d);
	for (int i = 0; i < 4; i++) o[i] = (a[i]*(1-fx) + b[i]*fx)*(1-fy) + (c[i]*(1-fx) + d[i]*fx)*fy; }
static void shade(int i, int j, const V &p) {
	float c[4] = {p.r, p.g, p.b, p.a};
	if (texOn && tev == GX_MODULATE) { float t[4]; sample(p.s, p.t, t); for (int k = pure ? 3 : 0; k < 4; k++) c[k] = c[k] * t[k] / 255; }
	float a = c[3] / 255; for (int k = 0; k < 3; k++) fb[j][i][k] += (c[k] - fb[j][i][k]) * a; }
int simSkip = 0; // a frame nobody looks at: everything but the pixels
static void tri(const V &a, const V &b, const V &c) {
	float area = (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x); if (fabsf(area) < 1e-6f) return;
	int x0 = (int)floorf(fminf(a.x, fminf(b.x, c.x))) - 1, x1 = (int)ceilf(fmaxf(a.x, fmaxf(b.x, c.x))) + 1, y0 = (int)floorf(fminf(a.y, fminf(b.y, c.y))) - 1, y1 = (int)ceilf(fmaxf(a.y, fmaxf(b.y, c.y))) + 1;
	if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > simW) x1 = simW; if (y1 > 480) y1 = 480;
	for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) {
		float px = i + 7/12.f, py = j + 7/12.f;          // where the Wii samples a pixel
		float w0 = ((b.x-px)*(c.y-py) - (b.y-py)*(c.x-px)) / area, w1 = ((c.x-px)*(a.y-py) - (c.y-py)*(a.x-px)) / area, w2 = 1 - w0 - w1;
		if (w0 < 0 || w1 < 0 || w2 < 0) continue;
		V p; float *pp = &p.x; const float *pa = &a.x, *pb = &b.x, *pc = &c.x; for (int k = 0; k < 8; k++) pp[k] = pa[k]*w0 + pb[k]*w1 + pc[k]*w2;
		shade(i, j, p); } }
void GX_End(void) { if (simSkip) return; 
	if (prim == GX_LINESTRIP || vs.size() < 3) return;
	if (vs.size() == 4 && vs[0].y == vs[1].y && vs[1].x == vs[2].x && vs[2].y == vs[3].y && vs[3].x == vs[0].x) { // upright rectangle: no seam along the diagonal
		const V &a = vs[0], &c = vs[2]; float xl = a.x, xr = c.x, yt = a.y, yb = c.y; if (xr <= xl || yb <= yt) return;
		int i0 = (int)ceilf(xl - 7/12.f), i1 = (int)ceilf(xr - 7/12.f), j0 = (int)ceilf(yt - 7/12.f), j1 = (int)ceilf(yb - 7/12.f);
		if (i0 < 0) i0 = 0; if (j0 < 0) j0 = 0; if (i1 > simW) i1 = simW; if (j1 > 480) j1 = 480;
		for (int j = j0; j < j1; j++) for (int i = i0; i < i1; i++) { float fx = (i + 7/12.f - xl) / (xr - xl), fy = (j + 7/12.f - yt) / (yb - yt); V p;
			float *pp = &p.x; const float *p0 = &vs[0].x, *p1 = &vs[1].x, *p2 = &vs[2].x, *p3 = &vs[3].x;
			for (int k = 0; k < 8; k++) pp[k] = (p0[k]*(1-fx) + p1[k]*fx)*(1-fy) + (p3[k]*(1-fx) + p2[k]*fx)*fy;
			shade(i, j, p); }
		return; }
	for (size_t k = 1; k + 1 < vs.size(); k++) tri(vs[0], vs[k], vs[k+1]); }
}
