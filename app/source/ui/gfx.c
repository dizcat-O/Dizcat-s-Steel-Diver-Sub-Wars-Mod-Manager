#include "gfx.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "icons_t3x.h"
#include "bg_t3x.h"

static C3D_RenderTarget *s_top, *s_bot;
static C2D_Font s_font;
static C2D_TextBuf s_buf;
static C2D_SpriteSheet s_sheet[SH_COUNT];
static u64 s_last_tick, s_start_tick;
static float s_dt = 1.0f / 60.0f;
static double s_time;

#define TEXT_BUF_GLYPHS 12288

bool gx_init(void) {
    gfxInitDefault();
    gfxSet3D(false);
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return false;
    if (!C2D_Init(8192)) return false;
    C2D_Prepare();
    s_top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    s_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    s_font = C2D_FontLoadSystem(CFG_REGION_USA);
    s_buf = C2D_TextBufNew(TEXT_BUF_GLYPHS);
    s_sheet[SH_ICONS] = C2D_SpriteSheetLoadFromMem(icons_t3x, icons_t3x_size);
    s_sheet[SH_BG] = C2D_SpriteSheetLoadFromMem(bg_t3x, bg_t3x_size);
    s_start_tick = s_last_tick = svcGetSystemTick();
    return s_top && s_bot && s_buf;
}

void gx_exit(void) {
    for (int i = 0; i < SH_COUNT; i++) if (s_sheet[i]) C2D_SpriteSheetFree(s_sheet[i]);
    if (s_buf) C2D_TextBufDelete(s_buf);
    if (s_font) C2D_FontFree(s_font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
}

float gx_dt(void) { return s_dt; }
double gx_time(void) { return s_time; }

void gx_begin(void) {
    u64 now = svcGetSystemTick();
    float dt = (float)((double)(now - s_last_tick) / (double)SYSCLOCK_ARM11);
    s_last_tick = now;
    s_dt = clampf(dt, 0.001f, 0.05f);
    s_time = (double)(now - s_start_tick) / (double)SYSCLOCK_ARM11;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TextBufClear(s_buf);
}

void gx_end(void) { C3D_FrameEnd(0); }

void gx_target_top(void) {
    C2D_TargetClear(s_top, COL_BG0);
    C2D_SceneBegin(s_top);
}
void gx_target_bottom(void) {
    C2D_TargetClear(s_bot, COL_BG0);
    C2D_SceneBegin(s_bot);
}

u32 col_mix(u32 a, u32 b, float t) {
    t = clampf(t, 0, 1);
    u32 out = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        float ca = (float)((a >> sh) & 0xFF), cb = (float)((b >> sh) & 0xFF);
        out |= ((u32)(ca + (cb - ca) * t) & 0xFF) << sh;
    }
    return out;
}

/* ------------------------------------------------------------------ primitives */

void gx_rect(float x, float y, float w, float h, u32 c) {
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectSolid(x, y, 0, w, h, c);
}

void gx_grad_v(float x, float y, float w, float h, u32 top, u32 bottom) {
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectangle(x, y, 0, w, h, top, top, bottom, bottom);
}

void gx_grad_h(float x, float y, float w, float h, u32 left, u32 right) {
    if (w <= 0 || h <= 0) return;
    C2D_DrawRectangle(x, y, 0, w, h, left, right, left, right);
}

void gx_rrect_grad(float x, float y, float w, float h, int r, u32 top, u32 bottom) {
    if (w <= 0 || h <= 0) return;
    if (r > (int)(h / 2)) r = (int)(h / 2);
    if (r > (int)(w / 2)) r = (int)(w / 2);
    if (r < 1) { gx_grad_v(x, y, w, h, top, bottom); return; }
    gx_grad_v(x, y + r, w, h - 2 * r, col_mix(top, bottom, (float)r / h), col_mix(top, bottom, 1.0f - (float)r / h));
    for (int i = 0; i < r; i++) {
        float dy = (float)r - (float)i - 0.5f;
        float inset = (float)r - sqrtf((float)(r * r) - dy * dy);
        gx_rect(x + inset, y + i, w - 2 * inset, 1, col_mix(top, bottom, (float)i / h));
        gx_rect(x + inset, y + h - 1 - i, w - 2 * inset, 1, col_mix(top, bottom, 1.0f - (float)i / h));
    }
}

void gx_ring(float x, float y, float r, float th, u32 c) {
    const int n = r > 20 ? 40 : 24;
    for (int k = 0; k < n; k++) {
        float a0 = (float)k * 6.2831853f / n, a1 = (float)(k + 1) * 6.2831853f / n;
        C2D_DrawLine(x + cosf(a0) * r, y + sinf(a0) * r, c, x + cosf(a1) * r, y + sinf(a1) * r, c, th, 0);
    }
}

void gx_rrect(float x, float y, float w, float h, int r, u32 c) {
    if (w <= 0 || h <= 0) return;
    if (r > (int)(h / 2)) r = (int)(h / 2);
    if (r > (int)(w / 2)) r = (int)(w / 2);
    if (r < 1) { gx_rect(x, y, w, h, c); return; }
    gx_rect(x, y + r, w, h - 2 * r, c);
    for (int i = 0; i < r; i++) {
        float dy = (float)r - (float)i - 0.5f;
        float inset = (float)r - sqrtf((float)(r * r) - dy * dy);
        gx_rect(x + inset, y + i, w - 2 * inset, 1, c);
        gx_rect(x + inset, y + h - 1 - i, w - 2 * inset, 1, c);
    }
}

void gx_rrect_outline(float x, float y, float w, float h, int r, u32 c) {
    if (w <= 2 || h <= 2) return;
    if (r > (int)(h / 2)) r = (int)(h / 2);
    if (r > (int)(w / 2)) r = (int)(w / 2);
    gx_rect(x + r, y, w - 2 * r, 1, c);
    gx_rect(x + r, y + h - 1, w - 2 * r, 1, c);
    gx_rect(x, y + r, 1, h - 2 * r, c);
    gx_rect(x + w - 1, y + r, 1, h - 2 * r, c);
    for (int i = 0; i < r; i++) {
        float dy = (float)r - (float)i - 0.5f;
        float inset = (float)r - sqrtf((float)(r * r) - dy * dy);
        gx_rect(x + inset, y + i, 1, 1, c);
        gx_rect(x + w - 1 - inset, y + i, 1, 1, c);
        gx_rect(x + inset, y + h - 1 - i, 1, 1, c);
        gx_rect(x + w - 1 - inset, y + h - 1 - i, 1, 1, c);
    }
}

void gx_shadow_rrect(float x, float y, float w, float h, int r, float spread) {
    for (int i = 3; i >= 1; i--) {
        float s = spread * (float)i / 3.0f;
        gx_rrect(x - s, y - s + 2, w + 2 * s, h + 2 * s, r + (int)s, RGBA(0, 0, 0, 22));
    }
}

void gx_circle(float x, float y, float r, u32 c) {
    if (r <= 0) return;
    C2D_DrawCircleSolid(x, y, 0, r, c);
}

void gx_line(float x0, float y0, float x1, float y1, float th, u32 c) {
    C2D_DrawLine(x0, y0, c, x1, y1, c, th, 0);
}

void gx_tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 c) {
    C2D_DrawTriangle(x0, y0, c, x1, y1, c, x2, y2, c, 0);
}

/* ------------------------------------------------------------------ text */

static bool parse(C2D_Text *t, const char *s) {
    if (!s || !*s) return false;
    C2D_TextFontParse(t, s_font, s_buf, s);
    return true;
}

float gx_text_w(const char *s, float scale) {
    C2D_Text t;
    float w = 0, h = 0;
    if (!parse(&t, s)) return 0;
    C2D_TextGetDimensions(&t, scale, scale, &w, &h);
    return w;
}

void gx_text(float x, float y, float scale, u32 c, int align, const char *s) {
    C2D_Text t;
    if (!parse(&t, s)) return;
    u32 fl = C2D_WithColor | (align == TX_CENTER ? C2D_AlignCenter : align == TX_RIGHT ? C2D_AlignRight : C2D_AlignLeft);
    C2D_DrawText(&t, fl, x, y, 0, scale, scale, c);
}

void gx_textf(float x, float y, float scale, u32 c, int align, const char *fmt, ...) {
    char tmp[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    gx_text(x, y, scale, c, align, tmp);
}

void gx_text_fit(float x, float y, float maxw, float scale, u32 c, int align, const char *s) {
    C2D_Text t;
    float w = 0, h = 0;
    if (!parse(&t, s)) return;
    C2D_TextGetDimensions(&t, scale, scale, &w, &h);
    float sx = scale;
    if (w > maxw && w > 0) sx = scale * maxw / w;
    if (sx < scale * 0.55f) sx = scale * 0.55f;     /* never get unreadable: let it overflow a little */
    u32 fl = C2D_WithColor | (align == TX_CENTER ? C2D_AlignCenter : align == TX_RIGHT ? C2D_AlignRight : C2D_AlignLeft);
    C2D_DrawText(&t, fl, x, y + (scale - sx) * 8.0f, 0, sx, sx, c);
}

/* ------------------------------------------------------------------ game art */

void gx_img_size(int sheet, int idx, float *w, float *h) {
    *w = *h = 0;
    if (sheet < 0 || sheet >= SH_COUNT || !s_sheet[sheet]) return;
    if (idx < 0 || (size_t)idx >= C2D_SpriteSheetCount(s_sheet[sheet])) return;
    C2D_Image im = C2D_SpriteSheetGetImage(s_sheet[sheet], (size_t)idx);
    *w = im.subtex->width;
    *h = im.subtex->height;
}

void gx_img(int sheet, int idx, float x, float y, float w, float h, float alpha, bool dim) {
    if (sheet < 0 || sheet >= SH_COUNT || !s_sheet[sheet]) return;
    if (idx < 0 || (size_t)idx >= C2D_SpriteSheetCount(s_sheet[sheet])) return;
    C2D_Image im = C2D_SpriteSheetGetImage(s_sheet[sheet], (size_t)idx);
    C2D_ImageTint tint;
    u8 a8 = (u8)(clampf(alpha, 0, 1) * 255.0f);
    if (dim) C2D_PlainImageTint(&tint, C2D_Color32(5, 24, 38, a8), 0.62f);
    else C2D_AlphaImageTint(&tint, clampf(alpha, 0, 1));
    C2D_DrawImageAt(im, x, y, 0, &tint, w / (float)im.subtex->width, h / (float)im.subtex->height);
}

/* ------------------------------------------------------------------ previews */

int gx_pic_load(GxPreview *p, const uint8_t *d, size_t n) {
    p->ok = 0;
    if (n < 16 || n > 60000) return -1;
    p->sheet = C2D_SpriteSheetLoadFromMem(d, n);              /* the same loader as the app's own sprite sheets */
    if (!p->sheet) return -2;
    if (C2D_SpriteSheetCount(p->sheet) != 1) { C2D_SpriteSheetFree(p->sheet); return -3; }
    p->img = C2D_SpriteSheetGetImage(p->sheet, 0);
    p->ok = 1;
    return 0;
}

int gx_preview_load(GxPreview *p, const uint8_t *d, size_t n) {
    int rc = gx_pic_load(p, d, n);
    if (rc == 0 && (p->img.subtex->width != 128 || p->img.subtex->height != 64)) { gx_preview_free(p); return -4; }
    return rc;
}

/* a picture made at run time (the game's emblems): same layout tex3ds writes, top row first, 8x8 tiles in Morton order */
int gx_pic_from_rgba(GxPreview *p, const uint8_t *rgba, int w, int h) {
    p->ok = 0;
    if (w < 8 || h < 8 || w > 1024 || h > 1024 || (w & (w - 1)) || (h & (h - 1))) return -1;
    if (!C3D_TexInit(&p->tex, (u16)w, (u16)h, GPU_RGBA8)) return -2;
    u32 *dst = (u32 *)p->tex.data;
    for (int ty = 0; ty < h; ty += 8)
        for (int tx = 0; tx < w; tx += 8)
            for (int i = 0; i < 64; i++) {
                int x = (i & 1) | ((i & 4) >> 1) | ((i & 16) >> 2), y = ((i & 2) >> 1) | ((i & 8) >> 2) | ((i & 32) >> 3);
                const uint8_t *s = rgba + ((ty + y) * w + tx + x) * 4;
                *dst++ = ((u32)s[0] << 24) | ((u32)s[1] << 16) | ((u32)s[2] << 8) | s[3];
            }
    C3D_TexFlush(&p->tex);
    C3D_TexSetFilter(&p->tex, GPU_NEAREST, GPU_NEAREST);
    p->sub.width = (u16)w; p->sub.height = (u16)h;
    p->sub.left = 0.0f; p->sub.top = 1.0f; p->sub.right = 1.0f; p->sub.bottom = 0.0f;
    p->img.tex = &p->tex;
    p->img.subtex = &p->sub;
    p->own = 1;
    p->ok = 1;
    return 0;
}

void gx_preview_free(GxPreview *p) {
    if (p->ok) {
        if (p->own) C3D_TexDelete(&p->tex);
        else C2D_SpriteSheetFree(p->sheet);
    }
    p->ok = 0;
    p->own = 0;
}

void gx_preview_draw(const GxPreview *p, float x, float y, float w, float h, float alpha) {
    if (!p->ok) return;
    C2D_ImageTint tint;
    C2D_AlphaImageTint(&tint, clampf(alpha, 0, 1));
    C2D_DrawImageAt(p->img, x, y, 0, &tint, w / (float)p->img.subtex->width, h / (float)p->img.subtex->height);
}

/* ------------------------------------------------------------------ background */

#define NBUB 26
static struct { float x, y, r, sp, ph; } bub[NBUB];
static bool bub_init;

static uint32_t rnd_state = 0x1234ABCDu;
static float frand(void) {
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return (float)((rnd_state >> 8) & 0xFFFF) / 65535.0f;
}

void gx_bg_update(float dt) {
    if (!bub_init) {
        for (int i = 0; i < NBUB; i++) {
            bub[i].x = frand() * 400; bub[i].y = frand() * 240;
            bub[i].r = 1.5f + frand() * 4.5f; bub[i].sp = 8 + frand() * 22; bub[i].ph = frand() * 6.28f;
        }
        bub_init = true;
    }
    for (int i = 0; i < NBUB; i++) {
        bub[i].y -= bub[i].sp * dt;
        if (bub[i].y < -8) {
            bub[i].y = 248; bub[i].x = frand() * 400;
            bub[i].r = 1.5f + frand() * 4.5f; bub[i].sp = 8 + frand() * 22;
        }
    }
}

void gx_bg_draw(int w, int h, float parallax) {
    double t = s_time;
    if (w >= 400) {      /* top screen: the game's world map, slowly drifting */
        float ox = -10.0f;                     /* the map stays still: only light and bubbles move */
        gx_img(SH_BG, BG_MAP, ox, 0, 420, 240, 1.0f, false);
        gx_grad_v(0, 0, (float)w, (float)h, RGBA(20, 3, 30, 150), RGBA(13, 2, 18, 225));
    } else {             /* bottom screen: riveted steel plate */
        gx_img(SH_BG, BG_METAL, 0, 0, 320, 240, 1.0f, false);
        gx_grad_v(0, 0, (float)w, (float)h, RGBA(28, 4, 44, 170), RGBA(16, 2, 22, 225));
    }
    /* slow light shafts */
    for (int i = 0; i < 3; i++) {
        float cx = (float)(w * (0.2 + 0.3 * i)) + (float)sin(t * 0.25 + i * 2.1) * 8.0f - parallax * 0.2f;
        float wd = 36.0f + 10.0f * (float)sin(t * 0.4 + i);
        u32 c0 = RGBA(164, 120, 240, 20), c1 = RGBA(164, 120, 240, 0);
        C2D_DrawTriangle(cx - wd * 0.2f, 0, c0, cx + wd * 0.2f, 0, c0, cx + wd * 1.4f, (float)h, c1, 0);
        C2D_DrawTriangle(cx - wd * 0.2f, 0, c0, cx + wd * 1.4f, (float)h, c1, cx - wd * 1.0f, (float)h, c1, 0);
    }
    /* bubbles */
    for (int i = 0; i < NBUB; i++) {
        float bx = bub[i].x + sinf((float)t * 1.3f + bub[i].ph) * 6.0f - parallax * (0.3f + bub[i].r * 0.05f);
        while (bx < -10) bx += w + 20;
        while (bx > w + 10) bx -= w + 20;
        gx_circle(bx, bub[i].y, bub[i].r, RGBA(218, 170, 245, 38));
        gx_circle(bx - bub[i].r * 0.3f, bub[i].y - bub[i].r * 0.3f, bub[i].r * 0.35f, RGBA(255, 255, 255, 70));
    }
    /* surface wave */
    float py = 5.0f;
    for (int x = 0; x < w; x += 16) {
        float y0 = py + sinf((float)(t * 1.6 + x * 0.045)) * 2.0f;
        float y1 = py + sinf((float)(t * 1.6 + (x + 16) * 0.045)) * 2.0f;
        gx_line((float)x, y0, (float)(x + 16), y1, 1.5f, RGBA(208, 150, 245, 70));
    }
}
