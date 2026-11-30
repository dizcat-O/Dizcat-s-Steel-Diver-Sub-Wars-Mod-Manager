/* Thin citro2d layer: frame loop, text, rounded panels, easing, background. */
#ifndef GFX_H
#define GFX_H

#include <3ds.h>
#include <citro2d.h>
#include <math.h>
#include <stdbool.h>
#include "art.h"

#define SCR_TW 400
#define SCR_BW 320
#define SCR_H  240

/* ---- palette (deep purple + violet accent + brass) ---- */
#define RGBA(r, g, b, a) C2D_Color32((r), (g), (b), (a))
#define COL_BG0     RGBA(20, 8, 42, 255)
#define COL_BG1     RGBA(48, 22, 92, 255)
#define COL_PANEL   RGBA(38, 18, 72, 235)
#define COL_PANEL2  RGBA(62, 32, 112, 235)
#define COL_EDGE    RGBA(132, 92, 212, 255)
#define COL_TEXT    RGBA(242, 238, 252, 255)
#define COL_DIM     RGBA(172, 152, 208, 255)
#define COL_ACCENT  RGBA(182, 116, 255, 255)
#define COL_BRASS   RGBA(255, 176, 46, 255)
#define COL_GOOD    RGBA(88, 220, 130, 255)
#define COL_BAD     RGBA(255, 98, 92, 255)
#define COL_BLACK   RGBA(0, 0, 0, 255)

static inline u32 col_alpha(u32 c, float a) {          /* scale alpha of a packed color */
    u32 al = (u32)((c >> 24) * (a < 0 ? 0 : (a > 1 ? 1 : a)));
    return (c & 0x00FFFFFF) | (al << 24);
}
u32 col_mix(u32 a, u32 b, float t);

/* ---- easing / animation ---- */
static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline float approach(float cur, float tgt, float dt, float rate) {   /* frame-rate independent exp smoothing */
    return cur + (tgt - cur) * (1.0f - expf(-rate * dt));
}
static inline float ease_out_cubic(float t) { t = 1.0f - clampf(t, 0, 1); return 1.0f - t * t * t; }
static inline float ease_in_out(float t) { t = clampf(t, 0, 1); return t * t * (3.0f - 2.0f * t); }
static inline float ease_out_back(float t) {
    t = clampf(t, 0, 1) - 1.0f;
    const float c1 = 1.70158f, c3 = c1 + 1.0f;
    return 1.0f + c3 * t * t * t + c1 * t * t;
}

/* ---- lifecycle ---- */
bool gx_init(void);
void gx_exit(void);
float gx_dt(void);                        /* seconds since previous frame (clamped) */
double gx_time(void);                     /* seconds since start */
void gx_begin(void);                      /* C3D_FrameBegin + clear text buffer */
void gx_end(void);
void gx_target_top(void);
void gx_target_bottom(void);

/* ---- primitives ---- */
void gx_rect(float x, float y, float w, float h, u32 c);
void gx_grad_v(float x, float y, float w, float h, u32 top, u32 bottom);
void gx_grad_h(float x, float y, float w, float h, u32 left, u32 right);
void gx_rrect_grad(float x, float y, float w, float h, int r, u32 top, u32 bottom);   /* rounded, vertical gradient */
void gx_ring(float x, float y, float r, float th, u32 c);
void gx_rrect(float x, float y, float w, float h, int r, u32 c);
void gx_rrect_outline(float x, float y, float w, float h, int r, u32 c);
void gx_circle(float x, float y, float r, u32 c);
void gx_line(float x0, float y0, float x1, float y1, float th, u32 c);
void gx_tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c);
void gx_shadow_rrect(float x, float y, float w, float h, int r, float spread);

/* ---- text ---- */
enum { TX_LEFT = 0, TX_CENTER = 1, TX_RIGHT = 2 };
void gx_text(float x, float y, float scale, u32 c, int align, const char *s);
void gx_textf(float x, float y, float scale, u32 c, int align, const char *fmt, ...);
void gx_text_fit(float x, float y, float maxw, float scale, u32 c, int align, const char *s);
float gx_text_w(const char *s, float scale);

/* ---- game art (sprite sheets, see art.h) ---- */
void gx_img(int sheet, int idx, float x, float y, float w, float h, float alpha, bool dim);
void gx_img_size(int sheet, int idx, float *w, float *h);

/* ---- mod preview pictures (128x64 tex3ds atlas, see tools/sdmod/preview.py) ---- */
typedef struct { C2D_SpriteSheet sheet; C2D_Image img; int ok, own; C3D_Tex tex; Tex3DS_SubTexture sub; } GxPreview;
int gx_pic_load(GxPreview *p, const uint8_t *data, size_t len);          /* any one image tex3ds atlas, 0 on success */
int gx_preview_load(GxPreview *p, const uint8_t *data, size_t len);      /* same, but it must be 128x64 */
int gx_pic_from_rgba(GxPreview *p, const uint8_t *rgba, int w, int h);  /* RGBA8888, top row first; w, h: 8..1024, powers of two */
void gx_preview_free(GxPreview *p);
void gx_preview_draw(const GxPreview *p, float x, float y, float w, float h, float alpha);

/* ---- background ---- */
void gx_bg_update(float dt);
void gx_bg_draw(int w, int h, float parallax);

#endif
