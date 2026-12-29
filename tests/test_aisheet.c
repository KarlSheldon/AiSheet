#include "aisheet.h"
#include "font_engine.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL: %s (line %d)\n", msg, __LINE__); return 1; } \
    g_pass++; \
} while (0)

static int approx(double a, double b) { return fabs(a - b) < 1e-4; }

int main(void)
{
    AsApp app;
    as_app_init(&app);
    as_fonts_scan_defaults("support/Fonts");

    /* 1. Dynamic sparse grid & memory-bounded large cell strings */
    AsWorkbook *wb = app.wb;
    CHECK(wb && wb->sheet_count == 3, "3 default sheets created");
    CHECK(as_cell_mem_limit() >= 1024U, "cell memory limit is dynamic");

    char big_str[8193];
    memset(big_str, 'A', 8192);
    big_str[8192] = '\0';
    CHECK(as_sheet_set_cell(wb, 0, 100, 5000, big_str, 1), "set sparse cell CW5001 with 8KB text");
    AsCell *bc = as_sheet_get(wb->sheets[0], 100, 5000);
    CHECK(bc && bc->raw_len == 8192, "8KB dynamic cell preserved");
    as_sheet_clear_cell(wb, 0, 100, 5000, 1);

    /* 2. Formula Engine (Final Calc / Excel / Lotus 1-2-3) */
    as_sheet_set_cell(wb, 0, 0, 0, "10", 1);  /* A1 */
    as_sheet_set_cell(wb, 0, 0, 1, "20", 1);  /* A2 */
    as_sheet_set_cell(wb, 0, 0, 2, "30", 1);  /* A3 */
    as_sheet_set_cell(wb, 0, 0, 3, "40", 1);  /* A4 */
    as_sheet_set_cell(wb, 0, 1, 0, "=SUM(A1:A4)", 1);       /* B1 = 100 */
    as_sheet_set_cell(wb, 0, 1, 1, "=AVERAGE(A1:A4)", 1);   /* B2 = 25 */
    as_sheet_set_cell(wb, 0, 1, 2, "=IF(B1>50, MAX(A1:A4)*2, 0)", 1); /* B3 = 80 */
    as_sheet_set_cell(wb, 0, 1, 3, "@SUM(A1..A4)+10", 1);   /* B4 = 110 (Lotus 1-2-3 syntax) */
    as_sheet_set_cell(wb, 1, 0, 0, "7", 1);                 /* Sheet2!A1 = 7 */
    as_sheet_set_cell(wb, 0, 2, 0, "=Sheet2!A1*B1", 1);     /* C1 = 700 */
    as_sheet_set_cell(wb, 0, 2, 1, "=UPPER(\"amiga\") & \" 68060\"", 1); /* C2 */
    as_sheet_set_cell(wb, 0, 2, 2, "=1/0", 1);              /* C3 = #DIV/0! */
    as_sheet_set_cell(wb, 0, 2, 3, "=C4+1", 1);             /* C4 = #CIRC! */

    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 0)->num_val, 100.0), "SUM(A1:A4) == 100");
    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 1)->num_val, 25.0),  "AVERAGE == 25");
    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 2)->num_val, 80.0),  "IF/MAX == 80");
    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 3)->num_val, 110.0), "Lotus @SUM(A1..A4)+10 == 110");
    CHECK(approx(as_sheet_get(wb->sheets[0], 2, 0)->num_val, 700.0), "3D ref Sheet2!A1*B1 == 700");
    CHECK(strcmp(as_sheet_get(wb->sheets[0], 2, 1)->cached_str, "AMIGA 68060") == 0, "UPPER + & concat");
    CHECK(as_sheet_get(wb->sheets[0], 2, 2)->err == AS_ERR_DIV0, "DIV/0 detected");
    CHECK(as_sheet_get(wb->sheets[0], 2, 3)->err == AS_ERR_CIRC, "CIRC detected");
    as_sheet_clear_cell(wb, 0, 2, 2, 0);
    as_sheet_clear_cell(wb, 0, 2, 3, 0);

    /* 3. Undo / Redo */
    as_sheet_set_cell(wb, 0, 0, 0, "99", 1);
    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 0)->num_val, 189.0), "recalc after edit");
    CHECK(as_wb_undo(wb), "undo works");
    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 0)->num_val, 100.0), "recalc restored after undo");
    CHECK(as_wb_redo(wb), "redo works");
    CHECK(approx(as_sheet_get(wb->sheets[0], 1, 0)->num_val, 189.0), "recalc restored after redo");
    as_wb_undo(wb);

    /* 4. Embedded Graphics (ILBM), Editable Text Blocks, and Charts */
    uint32_t sample_img[16 * 16];
    for (int i = 0; i < 256; i++) sample_img[i] = 0xFF2060C0U;
    CHECK(as_img_save_ilbm("build/host/test_img.ilbm", sample_img, 16, 16), "save 24-bit ILBM");
    uint32_t *dec = NULL; int dw = 0, dh = 0;
    CHECK(as_img_load_file("build/host/test_img.ilbm", &dec, &dw, &dh) && dw == 16 && dh == 16, "decode ILBM");
    int img_id = as_sheet_add_image(wb->sheets[0], dec, dw, dh, 200, 100, 64, 64, "test_img.ilbm");
    free(dec);
    CHECK(img_id > 0, "embedded image added");

    int tb_id = as_sheet_add_textblock(wb->sheets[0], "Initial Note", 300, 50, 200, 60);
    AsObject *tbo = as_sheet_find_object(wb->sheets[0], tb_id);
    CHECK(tbo != NULL, "textblock created");
    as_sheet_obj_set_text(tbo, "Updated Editable Text Block");
    CHECK(strcmp(tbo->text, "Updated Editable Text Block") == 0, "textblock edited");

    int ch_id = as_sheet_add_chart(wb->sheets[0], AS_CHART_BAR, 0, 0, 0, 3, "Sales", 300, 130, 240, 140);
    CHECK(ch_id > 0, "chart added");

    /* 5. Native IFF FORM ASHT round-trip */
    CHECK(as_io_save_asht(wb, "build/host/test.asht"), "save IFF ASHT");
    AsWorkbook *wb2 = as_wb_create();
    CHECK(as_io_load_asht(wb2, "build/host/test.asht"), "load IFF ASHT");
    CHECK(approx(as_sheet_get(wb2->sheets[0], 1, 0)->num_val, 100.0), "ASHT formula round-trip");
    CHECK(wb2->sheets[0]->obj_count == 3, "ASHT preserves image, textblock, chart");
    as_wb_destroy(wb2);

    /* 6. Excel XLSX & XLS, Lotus 1-2-3 WK1, CSV, IFF FTXT */
    CHECK(as_io_save_xlsx(wb, "build/host/test.xlsx"), "save Excel XLSX");
    AsWorkbook *wb_x = as_wb_create();
    CHECK(as_io_load_xlsx(wb_x, "build/host/test.xlsx"), "load Excel XLSX");
    CHECK(approx(as_sheet_get(wb_x->sheets[0], 1, 0)->num_val, 100.0), "XLSX formula round-trip");
    as_wb_destroy(wb_x);

    CHECK(as_io_save_xls(wb, 0, "build/host/test.xls"), "save Excel BIFF2 XLS");

    CHECK(as_io_save_wk1(wb, 0, "build/host/test.wk1"), "save Lotus 1-2-3 WK1");
    AsWorkbook *wb_w = as_wb_create();
    CHECK(as_io_load_wk1(wb_w, 0, "build/host/test.wk1"), "load Lotus 1-2-3 WK1");
    CHECK(approx(as_sheet_get(wb_w->sheets[0], 0, 1)->num_val, 20.0), "WK1 numeric round-trip");
    as_wb_destroy(wb_w);

    CHECK(as_io_save_csv(wb, 0, "build/host/test.csv", ','), "save CSV");
    AsWorkbook *wb_c = as_wb_create();
    CHECK(as_io_load_csv(wb_c, 0, "build/host/test.csv", ','), "load CSV");
    CHECK(approx(as_sheet_get(wb_c->sheets[0], 0, 2)->num_val, 30.0), "CSV round-trip");
    as_wb_destroy(wb_c);

    CHECK(as_io_save_ftxt(wb, 0, "build/host/test.ftxt", 0), "save IFF FTXT DataType");

    /* 7. PDF 1.4 Export (Whole Sheet & Selection) */
    CHECK(as_export_pdf(wb, 0, "build/host/test_sheet.pdf", 0), "export whole sheet PDF");
    wb->sheets[0]->sel_c0 = 0; wb->sheets[0]->sel_r0 = 0;
    wb->sheets[0]->sel_c1 = 1; wb->sheets[0]->sel_r1 = 2;
    CHECK(as_export_pdf(wb, 0, "build/host/test_sel.pdf", 1), "export selection PDF");

    /* 8. Unified Font Engine (TTF / OTF / Intellifont) */
    CHECK(as_fonts_count() >= 4, "fonts initialized");
    int has_ttf = 0, has_otf = 0, has_if = 0;
    for (int i = 0; i < as_fonts_count(); i++) {
        AsFontInfo fi;
        if (as_fonts_get_info(i, &fi)) {
            if (fi.kind == AS_FONTTYPE_TRUETYPE) has_ttf = 1;
            if (fi.kind == AS_FONTTYPE_OPENTYPE) has_otf = 1;
            if (fi.kind == AS_FONTTYPE_INTELLIFONT) has_if = 1;
            if (fi.kind != AS_FONTTYPE_BITMAP) {
                AsGlyphBitmap gb;
                CHECK(as_fonts_render_glyph(i, 14, 0, 'A', 100, &gb), "render outline glyph 'A'");
            }
        }
    }
    CHECK(has_ttf && has_otf && has_if, "TTF, OTF, and Intellifont loaded & rendered");

    /* 9. Clipboard & Tabbed Toolbar UI Render */
    as_ui_dispatch_cmd(&app, AS_CMD_COPY);
    char *clip = as_plat_clip_read_text();
    CHECK(clip && strstr(clip, "100") != NULL, "clipboard FTXT copy works");
    free(clip);

    for (int t = 0; t < AS_TAB_COUNT; t++) {
        app.active_tab = t;
        as_render(&app);
        CHECK(app.fb != NULL && app.fb_w == 800 && app.fb_h == 600, "render tabbed toolbar frame");
    }
    CHECK(as_img_save_ppm("build/host/aisheet_preview.ppm", app.fb, app.fb_w, app.fb_h), "save preview PPM");

    as_app_shutdown(&app);
    printf("ALL %d AISHEET REGRESSION TESTS PASSED!\n", g_pass);
    return 0;
}
