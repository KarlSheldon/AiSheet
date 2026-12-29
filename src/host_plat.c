#ifndef __AMIGA__

#include "aisheet.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define AS_HOST_CLIP_UNITS 10
static int       g_host_clip_unit = 0;
static char     *g_host_clip_text[AS_HOST_CLIP_UNITS];
static uint32_t *g_host_clip_img[AS_HOST_CLIP_UNITS];
static int       g_host_clip_w[AS_HOST_CLIP_UNITS];
static int       g_host_clip_h[AS_HOST_CLIP_UNITS];

int  as_plat_init(AsApp *app) { (void)app; return 1; }
void as_plat_shutdown(AsApp *app)
{
    (void)app;
    for (int i = 0; i < AS_HOST_CLIP_UNITS; i++) {
        free(g_host_clip_text[i]); g_host_clip_text[i] = NULL;
        free(g_host_clip_img[i]);  g_host_clip_img[i] = NULL;
        g_host_clip_w[i] = g_host_clip_h[i] = 0;
    }
    g_host_clip_unit = 0;
}
void as_plat_present(AsApp *app) { (void)app; }
int  as_plat_poll_event(AsApp *app, AsEvent *ev) { (void)app; if (ev) ev->type = AS_EV_QUIT; return 1; }
void as_plat_set_title(AsApp *app, const char *title) { (void)app; (void)title; }
void as_plat_sync_toolbar(AsApp *app) { (void)app; }
int  as_plat_file_dialog(AsApp *app, const char *title, int save, char *path_out, size_t cap)
{
    (void)app; (void)title; (void)save; (void)path_out; (void)cap;
    return 0;
}
int  as_plat_font_dialog(AsApp *app, char *font_name_out, size_t cap, int *size_out)
{
    (void)app; (void)font_name_out; (void)cap; (void)size_out;
    return 0;
}

size_t as_plat_avail_mem(void)
{
    return 64U * 1024U * 1024U; /* 64 MB simulated Fast RAM on host */
}

void as_plat_get_date(int *year, int *month, int *day)
{
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    if (tm) {
        if (year) *year = tm->tm_year + 1900;
        if (month) *month = tm->tm_mon + 1;
        if (day) *day = tm->tm_mday;
    } else {
        if (year) *year = 2026;
        if (month) *month = 12;
        if (day) *day = 29;
    }
}

int as_plat_file_exists(const char *path)
{
    struct stat st;
    return (path && *path && stat(path, &st) == 0);
}

void as_plat_clip_set_unit(int unit)
{
    if (unit < 0) unit = 0;
    if (unit >= AS_HOST_CLIP_UNITS) unit %= AS_HOST_CLIP_UNITS;
    g_host_clip_unit = unit;
}

int as_plat_clip_get_unit(void)
{
    return g_host_clip_unit;
}

int as_plat_clip_write_text(const char *text)
{
    int u = g_host_clip_unit;
    free(g_host_clip_text[u]);
    g_host_clip_text[u] = text ? as_strdup(text) : NULL;
    return g_host_clip_text[u] != NULL;
}

char *as_plat_clip_read_text(void)
{
    int u = g_host_clip_unit;
    return g_host_clip_text[u] ? as_strdup(g_host_clip_text[u]) : NULL;
}

int as_plat_clip_write_ilbm(const uint32_t *argb, int w, int h)
{
    if (!argb || w <= 0 || h <= 0) return 0;
    int u = g_host_clip_unit;
    free(g_host_clip_img[u]);
    size_t sz = (size_t)w * (size_t)h * sizeof(uint32_t);
    g_host_clip_img[u] = (uint32_t *)malloc(sz);
    if (!g_host_clip_img[u]) return 0;
    memcpy(g_host_clip_img[u], argb, sz);
    g_host_clip_w[u] = w; g_host_clip_h[u] = h;
    return 1;
}

int as_plat_clip_read_ilbm(uint32_t **argb_out, int *w_out, int *h_out)
{
    int u = g_host_clip_unit;
    if (!g_host_clip_img[u] || g_host_clip_w[u] <= 0 || g_host_clip_h[u] <= 0) return 0;
    size_t sz = (size_t)g_host_clip_w[u] * (size_t)g_host_clip_h[u] * sizeof(uint32_t);
    uint32_t *cp = (uint32_t *)malloc(sz);
    if (!cp) return 0;
    memcpy(cp, g_host_clip_img[u], sz);
    *argb_out = cp; *w_out = g_host_clip_w[u]; *h_out = g_host_clip_h[u];
    return 1;
}

int as_plat_dt_import_image(const char *path, uint32_t **argb_out, int *w_out, int *h_out)
{
    (void)path; (void)argb_out; (void)w_out; (void)h_out;
    return 0; /* Host falls through to pure-C ILBM/BMP/PPM decoder in ilbm.c */
}

int as_plat_dt_import_text(const char *path, char **text_out)
{
    if (text_out) *text_out = NULL;
    if (!path || !text_out) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 4 * 1024 * 1024) { fclose(f); return 0; }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 0; }
    size_t nr = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[nr] = '\0';
    *text_out = buf;
    return 1;
}

int as_plat_dt_export_image(const char *path, const uint32_t *argb, int w, int h)
{
    return as_img_save_ilbm(path, argb, w, h);
}

int as_plat_dt_export_text(const char *path, const char *text)
{
    (void)path; (void)text;
    return 0;
}

int as_plat_wb_font_scan(void (*cb)(const char *name, int size, void *ud), void *ud)
{
    (void)cb; (void)ud;
    return 0;
}

void *as_plat_wb_font_open(const char *name, int size) { (void)name; (void)size; return NULL; }
void  as_plat_wb_font_close(void *handle) { (void)handle; }
int   as_plat_wb_font_render(void *handle, char ch, uint8_t style_flags,
                             uint8_t **alpha_out, int *w_out, int *h_out,
                             int *left_out, int *top_out, int *adv_out)
{
    (void)handle; (void)ch; (void)style_flags;
    (void)alpha_out; (void)w_out; (void)h_out; (void)left_out; (void)top_out; (void)adv_out;
    return 0;
}

#endif /* !__AMIGA__ */
