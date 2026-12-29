#include "aisheet.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *as_err_string(AsErrCode err)
{
    switch (err) {
        case AS_ERR_DIV0:   return "#DIV/0!";
        case AS_ERR_REF:    return "#REF!";
        case AS_ERR_NAME:   return "#NAME?";
        case AS_ERR_VALUE:  return "#VALUE!";
        case AS_ERR_CIRC:   return "#CIRC!";
        case AS_ERR_SYNTAX: return "#ERR!";
        case AS_ERR_NUM:    return "#NUM!";
        default:            return "";
    }
}

typedef struct FVal {
    int       is_str;
    AsErrCode err;
    double    num;
    char      str[512];
} FVal;

typedef struct FParser {
    AsWorkbook *wb;
    int         sheet_idx;
    const char *p;
} FParser;

static FVal fv_num(double v)
{
    FVal r;
    memset(&r, 0, sizeof(r));
    if (!isfinite(v)) { r.err = AS_ERR_NUM; return r; }
    r.num = v;
    return r;
}

static FVal fv_str(const char *s)
{
    FVal r;
    memset(&r, 0, sizeof(r));
    r.is_str = 1;
    as_strlcpy(r.str, s ? s : "", sizeof(r.str));
    return r;
}

static FVal fv_err(AsErrCode e)
{
    FVal r;
    memset(&r, 0, sizeof(r));
    r.err = e;
    return r;
}

static void skip_ws(FParser *fp)
{
    while (*fp->p == ' ' || *fp->p == '\t' || *fp->p == '\r' || *fp->p == '\n') fp->p++;
}

static void eval_cell(AsWorkbook *wb, int sheet_idx, AsCell *c);
static FVal parse_expr(FParser *fp);

static FVal read_cell_val(AsWorkbook *wb, int sidx, uint32_t col, uint32_t row)
{
    if (sidx < 0 || sidx >= wb->sheet_count) return fv_err(AS_ERR_REF);
    AsCell *c = as_sheet_get(wb->sheets[sidx], col, row);
    if (!c || c->type == AS_CELL_EMPTY) return fv_num(0.0);
    if (c->type == AS_CELL_FORMULA) {
        if (c->eval_state == 1) return fv_err(AS_ERR_CIRC);
        if (c->eval_state == 0) eval_cell(wb, sidx, c);
    }
    if (c->err != AS_ERR_NONE) return fv_err(c->err);
    if (c->type == AS_CELL_TEXT) {
        const char *s = (c->raw && c->raw[0] == '\'') ? c->raw + 1 : (c->raw ? c->raw : "");
        return fv_str(s);
    }
    if (c->type == AS_CELL_FORMULA && c->is_str_res) {
        return fv_str(c->cached_str ? c->cached_str : "");
    }
    return fv_num(c->num_val);
}

/* Parse optional SheetName! prefix */
static int parse_sheet_prefix(FParser *fp, int *sheet_out)
{
    const char *save = fp->p;
    char sname[64];
    int n = 0;
    if (*fp->p == '\'') {
        fp->p++;
        while (*fp->p && *fp->p != '\'' && n < 63) sname[n++] = *fp->p++;
        if (*fp->p != '\'') { fp->p = save; return 0; }
        fp->p++;
    } else {
        while ((isalnum((unsigned char)*fp->p) || *fp->p == '_') && n < 63) sname[n++] = *fp->p++;
    }
    sname[n] = '\0';
    if (n > 0 && *fp->p == '!') {
        fp->p++;
        int idx = as_wb_find_sheet(fp->wb, sname);
        *sheet_out = idx;
        return 1;
    }
    fp->p = save;
    return 0;
}

typedef struct RangeSpec {
    int      sheet_idx;
    uint32_t c0, r0, c1, r1;
    int      is_range;
} RangeSpec;

static int try_parse_range(FParser *fp, RangeSpec *rs)
{
    const char *save = fp->p;
    skip_ws(fp);
    int sidx = fp->sheet_idx;
    if (parse_sheet_prefix(fp, &sidx)) {
        if (sidx < 0) { fp->p = save; return 0; }
    }
    uint32_t c0, r0, c1, r1;
    const char *ep = NULL;
    if (!as_parse_cell_ref(fp->p, &c0, &r0, &ep)) {
        fp->p = save;
        return 0;
    }
    /* Make sure it's not a function name followed by '(' */
    if (*ep == '(') {
        fp->p = save;
        return 0;
    }
    fp->p = ep;
    rs->sheet_idx = sidx;
    rs->c0 = rs->c1 = c0;
    rs->r0 = rs->r1 = r0;
    rs->is_range = 0;

    if (*fp->p == ':' || (*fp->p == '.' && fp->p[1] == '.')) {
        fp->p += (*fp->p == ':') ? 1 : 2;
        if (as_parse_cell_ref(fp->p, &c1, &r1, &ep)) {
            fp->p = ep;
            if (c1 < c0) { uint32_t t = c0; c0 = c1; c1 = t; }
            if (r1 < r0) { uint32_t t = r0; r0 = r1; r1 = t; }
            rs->c0 = c0; rs->r0 = r0; rs->c1 = c1; rs->r1 = r1;
            rs->is_range = 1;
        }
    }
    return 1;
}

static int dbl_cmp(const void *a, const void *b)
{
    double da = *(const double *)a, db = *(const double *)b;
    return (da < db) ? -1 : (da > db ? 1 : 0);
}

static int match_criteria(const FVal *v, const char *crit)
{
    if (!crit || !*crit) return 0;
    if (crit[0] == '>' && crit[1] == '=') return !v->is_str && v->num >= strtod(crit + 2, NULL);
    if (crit[0] == '<' && crit[1] == '=') return !v->is_str && v->num <= strtod(crit + 2, NULL);
    if (crit[0] == '<' && crit[1] == '>') {
        char *ep = NULL;
        double tv = strtod(crit + 2, &ep);
        if (ep && *ep == '\0' && !v->is_str) return fabs(v->num - tv) > 1e-9;
        return as_strcasecmp(v->str, crit + 2) != 0;
    }
    if (crit[0] == '>') return !v->is_str && v->num > strtod(crit + 1, NULL);
    if (crit[0] == '<') return !v->is_str && v->num < strtod(crit + 1, NULL);
    if (crit[0] == '=') crit++;
    char *ep = NULL;
    double tv = strtod(crit, &ep);
    if (ep && ep != crit && *ep == '\0') {
        return !v->is_str && fabs(v->num - tv) < 1e-9;
    }
    return v->is_str && as_strcasecmp(v->str, crit) == 0;
}

static FVal eval_function(FParser *fp, const char *name)
{
    /* Special range-aware functions */
    if (as_strcasecmp(name, "SUM") == 0 ||
        as_strcasecmp(name, "AVERAGE") == 0 || as_strcasecmp(name, "AVG") == 0 ||
        as_strcasecmp(name, "MIN") == 0 || as_strcasecmp(name, "MAX") == 0 ||
        as_strcasecmp(name, "COUNT") == 0 || as_strcasecmp(name, "COUNTA") == 0 ||
        as_strcasecmp(name, "STDEV") == 0 || as_strcasecmp(name, "VAR") == 0 ||
        as_strcasecmp(name, "MEDIAN") == 0) {
        double sum = 0.0, mn = 1e300, mx = -1e300;
        int cnt = 0, cnta = 0;
        double *vals = NULL;
        int vcap = 0;
        int need_arr = (as_strcasecmp(name, "STDEV") == 0 ||
                        as_strcasecmp(name, "VAR") == 0 ||
                        as_strcasecmp(name, "MEDIAN") == 0);
        skip_ws(fp);
        while (*fp->p && *fp->p != ')') {
            RangeSpec rs;
            if (try_parse_range(fp, &rs) && rs.is_range) {
                for (uint32_t r = rs.r0; r <= rs.r1; r++) {
                    for (uint32_t c = rs.c0; c <= rs.c1; c++) {
                        AsCell *cell = as_sheet_get(fp->wb->sheets[rs.sheet_idx], c, r);
                        if (!cell || cell->type == AS_CELL_EMPTY) continue;
                        FVal v = read_cell_val(fp->wb, rs.sheet_idx, c, r);
                        if (v.err != AS_ERR_NONE) { free(vals); return v; }
                        cnta++;
                        if (!v.is_str) {
                            sum += v.num;
                            if (v.num < mn) mn = v.num;
                            if (v.num > mx) mx = v.num;
                            if (need_arr) {
                                if (cnt >= vcap) {
                                    vcap = vcap ? vcap * 2 : 32;
                                    double *nv = (double *)realloc(vals, (size_t)vcap * sizeof(double));
                                    if (nv) vals = nv;
                                }
                                if (vals && cnt < vcap) vals[cnt] = v.num;
                            }
                            cnt++;
                        }
                    }
                }
            } else {
                FVal v = parse_expr(fp);
                if (v.err != AS_ERR_NONE) { free(vals); return v; }
                cnta++;
                if (!v.is_str) {
                    sum += v.num;
                    if (v.num < mn) mn = v.num;
                    if (v.num > mx) mx = v.num;
                    if (need_arr) {
                        if (cnt >= vcap) {
                            vcap = vcap ? vcap * 2 : 32;
                            double *nv = (double *)realloc(vals, (size_t)vcap * sizeof(double));
                            if (nv) vals = nv;
                        }
                        if (vals && cnt < vcap) vals[cnt] = v.num;
                    }
                    cnt++;
                }
            }
            skip_ws(fp);
            if (*fp->p == ',' || *fp->p == ';') { fp->p++; skip_ws(fp); }
            else break;
        }
        if (*fp->p == ')') fp->p++;

        FVal res = fv_num(0.0);
        if (as_strcasecmp(name, "SUM") == 0) res = fv_num(sum);
        else if (as_strcasecmp(name, "COUNT") == 0) res = fv_num((double)cnt);
        else if (as_strcasecmp(name, "COUNTA") == 0) res = fv_num((double)cnta);
        else if (as_strcasecmp(name, "AVERAGE") == 0 || as_strcasecmp(name, "AVG") == 0)
            res = (cnt > 0) ? fv_num(sum / cnt) : fv_err(AS_ERR_DIV0);
        else if (as_strcasecmp(name, "MIN") == 0) res = fv_num(cnt > 0 ? mn : 0.0);
        else if (as_strcasecmp(name, "MAX") == 0) res = fv_num(cnt > 0 ? mx : 0.0);
        else if (as_strcasecmp(name, "MEDIAN") == 0) {
            if (cnt == 0 || !vals) res = fv_num(0.0);
            else {
                qsort(vals, (size_t)cnt, sizeof(double), dbl_cmp);
                res = (cnt & 1) ? fv_num(vals[cnt / 2]) : fv_num(0.5 * (vals[cnt / 2 - 1] + vals[cnt / 2]));
            }
        } else if (as_strcasecmp(name, "VAR") == 0 || as_strcasecmp(name, "STDEV") == 0) {
            if (cnt < 2 || !vals) res = fv_err(AS_ERR_DIV0);
            else {
                double mean = sum / cnt, sq = 0.0;
                for (int i = 0; i < cnt; i++) {
                    double d = vals[i] - mean;
                    sq += d * d;
                }
                double var = sq / (cnt - 1);
                res = (as_strcasecmp(name, "VAR") == 0) ? fv_num(var) : fv_num(sqrt(var));
            }
        }
        free(vals);
        return res;
    }

    if (as_strcasecmp(name, "COUNTIF") == 0 || as_strcasecmp(name, "SUMIF") == 0) {
        RangeSpec rs, sum_rs;
        int has_sum_rs = 0;
        if (!try_parse_range(fp, &rs)) return fv_err(AS_ERR_VALUE);
        skip_ws(fp);
        if (*fp->p == ',' || *fp->p == ';') fp->p++;
        FVal crit = parse_expr(fp);
        char crit_s[128];
        if (crit.is_str) as_strlcpy(crit_s, crit.str, sizeof(crit_s));
        else snprintf(crit_s, sizeof(crit_s), "%.10g", crit.num);
        skip_ws(fp);
        if (*fp->p == ',' || *fp->p == ';') {
            fp->p++;
            has_sum_rs = try_parse_range(fp, &sum_rs);
        }
        skip_ws(fp);
        if (*fp->p == ')') fp->p++;
        double total = 0.0;
        int cnt = 0;
        for (uint32_t r = rs.r0; r <= rs.r1; r++) {
            for (uint32_t c = rs.c0; c <= rs.c1; c++) {
                FVal v = read_cell_val(fp->wb, rs.sheet_idx, c, r);
                if (match_criteria(&v, crit_s)) {
                    cnt++;
                    if (has_sum_rs) {
                        FVal sv = read_cell_val(fp->wb, sum_rs.sheet_idx,
                                                sum_rs.c0 + (c - rs.c0), sum_rs.r0 + (r - rs.r0));
                        if (!sv.is_str && sv.err == AS_ERR_NONE) total += sv.num;
                    } else if (!v.is_str) {
                        total += v.num;
                    }
                }
            }
        }
        return (as_strcasecmp(name, "COUNTIF") == 0) ? fv_num((double)cnt) : fv_num(total);
    }

    if (as_strcasecmp(name, "VLOOKUP") == 0 || as_strcasecmp(name, "HLOOKUP") == 0) {
        int is_v = (as_strcasecmp(name, "VLOOKUP") == 0);
        FVal key = parse_expr(fp);
        skip_ws(fp); if (*fp->p == ',' || *fp->p == ';') fp->p++;
        RangeSpec rs;
        if (!try_parse_range(fp, &rs)) return fv_err(AS_ERR_REF);
        skip_ws(fp); if (*fp->p == ',' || *fp->p == ';') fp->p++;
        FVal idxv = parse_expr(fp);
        int idx = (int)idxv.num;
        int exact = 0;
        skip_ws(fp);
        if (*fp->p == ',' || *fp->p == ';') {
            fp->p++;
            FVal ex = parse_expr(fp);
            exact = (ex.num == 0.0);
        }
        skip_ws(fp); if (*fp->p == ')') fp->p++;
        if (idx < 1) return fv_err(AS_ERR_VALUE);
        if (is_v) {
            if (rs.c0 + (uint32_t)(idx - 1) > rs.c1) return fv_err(AS_ERR_REF);
            for (uint32_t r = rs.r0; r <= rs.r1; r++) {
                FVal cv = read_cell_val(fp->wb, rs.sheet_idx, rs.c0, r);
                int eq = (key.is_str && cv.is_str) ? (as_strcasecmp(key.str, cv.str) == 0)
                                                   : (!key.is_str && !cv.is_str && fabs(key.num - cv.num) < 1e-9);
                if (eq || (!exact && !key.is_str && !cv.is_str && cv.num >= key.num)) {
                    return read_cell_val(fp->wb, rs.sheet_idx, rs.c0 + (uint32_t)(idx - 1), r);
                }
            }
        } else {
            if (rs.r0 + (uint32_t)(idx - 1) > rs.r1) return fv_err(AS_ERR_REF);
            for (uint32_t c = rs.c0; c <= rs.c1; c++) {
                FVal cv = read_cell_val(fp->wb, rs.sheet_idx, c, rs.r0);
                int eq = (key.is_str && cv.is_str) ? (as_strcasecmp(key.str, cv.str) == 0)
                                                   : (!key.is_str && !cv.is_str && fabs(key.num - cv.num) < 1e-9);
                if (eq) return read_cell_val(fp->wb, rs.sheet_idx, c, rs.r0 + (uint32_t)(idx - 1));
            }
        }
        return fv_err(AS_ERR_VALUE);
    }

    if (as_strcasecmp(name, "INDEX") == 0) {
        RangeSpec rs;
        if (!try_parse_range(fp, &rs)) return fv_err(AS_ERR_REF);
        skip_ws(fp); if (*fp->p == ',' || *fp->p == ';') fp->p++;
        FVal rv = parse_expr(fp);
        int r_off = (int)rv.num - 1;
        int c_off = 0;
        skip_ws(fp);
        if (*fp->p == ',' || *fp->p == ';') {
            fp->p++;
            FVal cv = parse_expr(fp);
            c_off = (int)cv.num - 1;
        }
        skip_ws(fp); if (*fp->p == ')') fp->p++;
        if (r_off < 0 || c_off < 0 || rs.r0 + (uint32_t)r_off > rs.r1 || rs.c0 + (uint32_t)c_off > rs.c1)
            return fv_err(AS_ERR_REF);
        return read_cell_val(fp->wb, rs.sheet_idx, rs.c0 + (uint32_t)c_off, rs.r0 + (uint32_t)r_off);
    }

    if (as_strcasecmp(name, "MATCH") == 0) {
        FVal key = parse_expr(fp);
        skip_ws(fp); if (*fp->p == ',' || *fp->p == ';') fp->p++;
        RangeSpec rs;
        if (!try_parse_range(fp, &rs)) return fv_err(AS_ERR_REF);
        skip_ws(fp);
        if (*fp->p == ',' || *fp->p == ';') { fp->p++; (void)parse_expr(fp); }
        skip_ws(fp); if (*fp->p == ')') fp->p++;
        int pos = 1;
        for (uint32_t r = rs.r0; r <= rs.r1; r++) {
            for (uint32_t c = rs.c0; c <= rs.c1; c++, pos++) {
                FVal cv = read_cell_val(fp->wb, rs.sheet_idx, c, r);
                int eq = (key.is_str && cv.is_str) ? (as_strcasecmp(key.str, cv.str) == 0)
                                                   : (!key.is_str && !cv.is_str && fabs(key.num - cv.num) < 1e-9);
                if (eq) return fv_num((double)pos);
            }
        }
        return fv_err(AS_ERR_VALUE);
    }

    if (as_strcasecmp(name, "NPV") == 0) {
        FVal rate = parse_expr(fp);
        double r = rate.num, npv = 0.0;
        int t = 1;
        skip_ws(fp);
        while (*fp->p == ',' || *fp->p == ';') {
            fp->p++;
            RangeSpec rs;
            if (try_parse_range(fp, &rs) && rs.is_range) {
                for (uint32_t row = rs.r0; row <= rs.r1; row++) {
                    for (uint32_t col = rs.c0; col <= rs.c1; col++) {
                        FVal cf = read_cell_val(fp->wb, rs.sheet_idx, col, row);
                        npv += cf.num / pow(1.0 + r, (double)t++);
                    }
                }
            } else {
                FVal cf = parse_expr(fp);
                npv += cf.num / pow(1.0 + r, (double)t++);
            }
            skip_ws(fp);
        }
        if (*fp->p == ')') fp->p++;
        return fv_num(npv);
    }

    /* Generic argument evaluation (up to 16 args) */
    FVal args[16];
    int nargs = 0;
    skip_ws(fp);
    while (*fp->p && *fp->p != ')' && nargs < 16) {
        args[nargs++] = parse_expr(fp);
        skip_ws(fp);
        if (*fp->p == ',' || *fp->p == ';') { fp->p++; skip_ws(fp); }
        else break;
    }
    if (*fp->p == ')') fp->p++;

    for (int i = 0; i < nargs; i++) {
        if (args[i].err != AS_ERR_NONE && as_strcasecmp(name, "IF") != 0) return args[i];
    }

    if (as_strcasecmp(name, "IF") == 0) {
        if (nargs < 2) return fv_err(AS_ERR_SYNTAX);
        if (args[0].err != AS_ERR_NONE) return args[0];
        if (args[0].num != 0.0) return args[1];
        return (nargs >= 3) ? args[2] : fv_num(0.0);
    }
    if (as_strcasecmp(name, "AND") == 0) {
        for (int i = 0; i < nargs; i++) if (args[i].num == 0.0) return fv_num(0.0);
        return fv_num(1.0);
    }
    if (as_strcasecmp(name, "OR") == 0) {
        for (int i = 0; i < nargs; i++) if (args[i].num != 0.0) return fv_num(1.0);
        return fv_num(0.0);
    }
    if (as_strcasecmp(name, "NOT") == 0) return fv_num((nargs >= 1 && args[0].num == 0.0) ? 1.0 : 0.0);
    if (as_strcasecmp(name, "ABS") == 0) return (nargs >= 1) ? fv_num(fabs(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "SQRT") == 0) {
        if (nargs < 1 || args[0].num < 0.0) return fv_err(AS_ERR_NUM);
        return fv_num(sqrt(args[0].num));
    }
    if (as_strcasecmp(name, "INT") == 0 || as_strcasecmp(name, "FLOOR") == 0)
        return (nargs >= 1) ? fv_num(floor(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "CEIL") == 0)
        return (nargs >= 1) ? fv_num(ceil(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "ROUND") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        double d = (nargs >= 2) ? args[1].num : 0.0;
        double f = pow(10.0, d);
        return fv_num(floor(args[0].num * f + 0.5) / f);
    }
    if (as_strcasecmp(name, "MOD") == 0) {
        if (nargs < 2 || args[1].num == 0.0) return fv_err(AS_ERR_DIV0);
        return fv_num(fmod(args[0].num, args[1].num));
    }
    if (as_strcasecmp(name, "POW") == 0 || as_strcasecmp(name, "POWER") == 0)
        return (nargs >= 2) ? fv_num(pow(args[0].num, args[1].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "EXP") == 0) return (nargs >= 1) ? fv_num(exp(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "LN") == 0) return (nargs >= 1 && args[0].num > 0) ? fv_num(log(args[0].num)) : fv_err(AS_ERR_NUM);
    if (as_strcasecmp(name, "LOG10") == 0 || as_strcasecmp(name, "LOG") == 0) {
        if (nargs < 1 || args[0].num <= 0.0) return fv_err(AS_ERR_NUM);
        if (nargs >= 2 && args[1].num > 0.0 && args[1].num != 1.0)
            return fv_num(log(args[0].num) / log(args[1].num));
        return fv_num(log10(args[0].num));
    }
    if (as_strcasecmp(name, "SIN") == 0) return (nargs >= 1) ? fv_num(sin(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "COS") == 0) return (nargs >= 1) ? fv_num(cos(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "TAN") == 0) return (nargs >= 1) ? fv_num(tan(args[0].num)) : fv_err(AS_ERR_SYNTAX);
    if (as_strcasecmp(name, "PI") == 0)  return fv_num(3.14159265358979323846);

    /* Financial functions */
    if (as_strcasecmp(name, "PMT") == 0) {
        if (nargs < 3) return fv_err(AS_ERR_SYNTAX);
        double r = args[0].num, n = args[1].num, pv = args[2].num;
        if (n == 0.0) return fv_err(AS_ERR_DIV0);
        if (fabs(r) < 1e-12) return fv_num(-pv / n);
        double p = pow(1.0 + r, n);
        return fv_num(-(pv * r * p) / (p - 1.0));
    }
    if (as_strcasecmp(name, "FV") == 0) {
        if (nargs < 3) return fv_err(AS_ERR_SYNTAX);
        double r = args[0].num, n = args[1].num, pmt = args[2].num;
        double pv = (nargs >= 4) ? args[3].num : 0.0;
        if (fabs(r) < 1e-12) return fv_num(-(pv + pmt * n));
        double p = pow(1.0 + r, n);
        return fv_num(-(pv * p + pmt * (p - 1.0) / r));
    }
    if (as_strcasecmp(name, "PV") == 0) {
        if (nargs < 3) return fv_err(AS_ERR_SYNTAX);
        double r = args[0].num, n = args[1].num, pmt = args[2].num;
        if (fabs(r) < 1e-12) return fv_num(-pmt * n);
        double p = pow(1.0 + r, n);
        return fv_num(-pmt * (1.0 - 1.0 / p) / r);
    }

    /* String functions */
    if (as_strcasecmp(name, "LEN") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        if (args[0].is_str) return fv_num((double)strlen(args[0].str));
        char tmp[64]; snprintf(tmp, sizeof(tmp), "%.10g", args[0].num);
        return fv_num((double)strlen(tmp));
    }
    if (as_strcasecmp(name, "LEFT") == 0) {
        if (nargs < 2) return fv_err(AS_ERR_SYNTAX);
        int k = (int)args[1].num; if (k < 0) k = 0;
        char buf[512]; as_strlcpy(buf, args[0].str, sizeof(buf));
        if ((size_t)k < strlen(buf)) buf[k] = '\0';
        return fv_str(buf);
    }
    if (as_strcasecmp(name, "RIGHT") == 0) {
        if (nargs < 2) return fv_err(AS_ERR_SYNTAX);
        int k = (int)args[1].num; if (k < 0) k = 0;
        size_t sl = strlen(args[0].str);
        return fv_str(((size_t)k >= sl) ? args[0].str : args[0].str + (sl - (size_t)k));
    }
    if (as_strcasecmp(name, "MID") == 0) {
        if (nargs < 3) return fv_err(AS_ERR_SYNTAX);
        int st = (int)args[1].num - 1; if (st < 0) st = 0;
        int ln = (int)args[2].num; if (ln < 0) ln = 0;
        size_t sl = strlen(args[0].str);
        if ((size_t)st >= sl) return fv_str("");
        char buf[512]; as_strlcpy(buf, args[0].str + st, sizeof(buf));
        if ((size_t)ln < strlen(buf)) buf[ln] = '\0';
        return fv_str(buf);
    }
    if (as_strcasecmp(name, "UPPER") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        char buf[512]; as_strlcpy(buf, args[0].str, sizeof(buf));
        for (size_t i = 0; buf[i]; i++) buf[i] = (char)toupper((unsigned char)buf[i]);
        return fv_str(buf);
    }
    if (as_strcasecmp(name, "LOWER") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        char buf[512]; as_strlcpy(buf, args[0].str, sizeof(buf));
        for (size_t i = 0; buf[i]; i++) buf[i] = (char)tolower((unsigned char)buf[i]);
        return fv_str(buf);
    }
    if (as_strcasecmp(name, "TRIM") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        const char *s = args[0].str;
        while (*s == ' ') s++;
        char buf[512]; as_strlcpy(buf, s, sizeof(buf));
        size_t l = strlen(buf);
        while (l > 0 && buf[l - 1] == ' ') buf[--l] = '\0';
        return fv_str(buf);
    }
    if (as_strcasecmp(name, "CONCAT") == 0 || as_strcasecmp(name, "CONCATENATE") == 0) {
        char buf[512]; buf[0] = '\0';
        size_t pos = 0;
        for (int i = 0; i < nargs; i++) {
            char piece[128];
            if (args[i].is_str) as_strlcpy(piece, args[i].str, sizeof(piece));
            else snprintf(piece, sizeof(piece), "%.10g", args[i].num);
            size_t pl = strlen(piece);
            if (pos + pl >= sizeof(buf)) pl = sizeof(buf) - 1 - pos;
            memcpy(buf + pos, piece, pl);
            pos += pl;
            buf[pos] = '\0';
        }
        return fv_str(buf);
    }

    /* Date functions */
    if (as_strcasecmp(name, "TODAY") == 0 || as_strcasecmp(name, "NOW") == 0) {
        int y, m, d;
        as_plat_get_date(&y, &m, &d);
        return fv_num((double)((y - 1900) * 365 + (m - 1) * 30 + (d - 1)));
    }
    if (as_strcasecmp(name, "YEAR") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        return fv_num((double)(1900 + (long)args[0].num / 365));
    }
    if (as_strcasecmp(name, "MONTH") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        return fv_num((double)((((long)args[0].num % 365) / 30) + 1));
    }
    if (as_strcasecmp(name, "DAY") == 0) {
        if (nargs < 1) return fv_err(AS_ERR_SYNTAX);
        return fv_num((double)((((long)args[0].num % 365) % 30) + 1));
    }

    return fv_err(AS_ERR_NAME);
}

static FVal parse_primary(FParser *fp)
{
    skip_ws(fp);
    if (*fp->p == '(') {
        fp->p++;
        FVal v = parse_expr(fp);
        skip_ws(fp);
        if (*fp->p == ')') fp->p++;
        return v;
    }
    if (*fp->p == '"') {
        fp->p++;
        char buf[512];
        int n = 0;
        while (*fp->p && n < 511) {
            if (*fp->p == '"') {
                if (fp->p[1] == '"') { buf[n++] = '"'; fp->p += 2; continue; }
                fp->p++;
                break;
            }
            buf[n++] = *fp->p++;
        }
        buf[n] = '\0';
        return fv_str(buf);
    }
    if (isdigit((unsigned char)*fp->p) || (*fp->p == '.' && isdigit((unsigned char)fp->p[1]))) {
        char *ep = NULL;
        double v = strtod(fp->p, &ep);
        if (ep && ep != fp->p) {
            fp->p = ep;
            return fv_num(v);
        }
    }
    /* Lotus 1-2-3 @FUNCTION(...) */
    if (*fp->p == '@') fp->p++;

    /* Try cell reference (possibly with Sheet!) */
    {
        RangeSpec rs;
        if (try_parse_range(fp, &rs) && !rs.is_range) {
            return read_cell_val(fp->wb, rs.sheet_idx, rs.c0, rs.r0);
        }
    }

    /* Identifier: function call or TRUE/FALSE */
    if (isalpha((unsigned char)*fp->p) || *fp->p == '_') {
        char ident[64];
        int n = 0;
        while ((isalnum((unsigned char)*fp->p) || *fp->p == '_') && n < 63) {
            ident[n++] = *fp->p++;
        }
        ident[n] = '\0';
        skip_ws(fp);
        if (*fp->p == '(') {
            fp->p++;
            return eval_function(fp, ident);
        }
        if (as_strcasecmp(ident, "TRUE") == 0) return fv_num(1.0);
        if (as_strcasecmp(ident, "FALSE") == 0) return fv_num(0.0);
        return fv_err(AS_ERR_NAME);
    }

    return fv_err(AS_ERR_SYNTAX);
}

static FVal parse_unary(FParser *fp)
{
    skip_ws(fp);
    if (*fp->p == '+') { fp->p++; return parse_unary(fp); }
    if (*fp->p == '-') {
        fp->p++;
        FVal v = parse_unary(fp);
        if (v.err != AS_ERR_NONE) return v;
        if (v.is_str) return fv_err(AS_ERR_VALUE);
        return fv_num(-v.num);
    }
    return parse_primary(fp);
}

static FVal parse_power(FParser *fp)
{
    FVal left = parse_unary(fp);
    skip_ws(fp);
    if (*fp->p == '^') {
        fp->p++;
        FVal right = parse_power(fp);
        if (left.err != AS_ERR_NONE) return left;
        if (right.err != AS_ERR_NONE) return right;
        return fv_num(pow(left.num, right.num));
    }
    return left;
}

static FVal parse_mul(FParser *fp)
{
    FVal left = parse_power(fp);
    for (;;) {
        skip_ws(fp);
        char op = *fp->p;
        if (op != '*' && op != '/') break;
        fp->p++;
        FVal right = parse_power(fp);
        if (left.err != AS_ERR_NONE) return left;
        if (right.err != AS_ERR_NONE) return right;
        if (op == '*') left = fv_num(left.num * right.num);
        else {
            if (fabs(right.num) < 1e-15) return fv_err(AS_ERR_DIV0);
            left = fv_num(left.num / right.num);
        }
    }
    return left;
}

static FVal parse_add(FParser *fp)
{
    FVal left = parse_mul(fp);
    for (;;) {
        skip_ws(fp);
        char op = *fp->p;
        if (op != '+' && op != '-') break;
        fp->p++;
        FVal right = parse_mul(fp);
        if (left.err != AS_ERR_NONE) return left;
        if (right.err != AS_ERR_NONE) return right;
        left = (op == '+') ? fv_num(left.num + right.num) : fv_num(left.num - right.num);
    }
    return left;
}

static FVal parse_concat(FParser *fp)
{
    FVal left = parse_add(fp);
    for (;;) {
        skip_ws(fp);
        if (*fp->p != '&') break;
        fp->p++;
        FVal right = parse_add(fp);
        if (left.err != AS_ERR_NONE) return left;
        if (right.err != AS_ERR_NONE) return right;
        char a[256], b[256], out[512];
        if (left.is_str) as_strlcpy(a, left.str, sizeof(a));
        else snprintf(a, sizeof(a), "%.10g", left.num);
        if (right.is_str) as_strlcpy(b, right.str, sizeof(b));
        else snprintf(b, sizeof(b), "%.10g", right.num);
        snprintf(out, sizeof(out), "%s%s", a, b);
        left = fv_str(out);
    }
    return left;
}

static FVal parse_expr(FParser *fp)
{
    FVal left = parse_concat(fp);
    skip_ws(fp);
    int op = 0;
    if (fp->p[0] == '<' && fp->p[1] == '=') { op = 1; fp->p += 2; }
    else if (fp->p[0] == '>' && fp->p[1] == '=') { op = 2; fp->p += 2; }
    else if ((fp->p[0] == '<' && fp->p[1] == '>') || (fp->p[0] == '!' && fp->p[1] == '=')) { op = 3; fp->p += 2; }
    else if (fp->p[0] == '=') { op = 4; fp->p++; }
    else if (fp->p[0] == '<') { op = 5; fp->p++; }
    else if (fp->p[0] == '>') { op = 6; fp->p++; }
    if (op == 0) return left;

    FVal right = parse_concat(fp);
    if (left.err != AS_ERR_NONE) return left;
    if (right.err != AS_ERR_NONE) return right;

    int cmp = 0;
    if (left.is_str && right.is_str) cmp = as_strcasecmp(left.str, right.str);
    else {
        double d = left.num - right.num;
        cmp = (fabs(d) < 1e-12) ? 0 : (d < 0 ? -1 : 1);
    }
    int res = 0;
    switch (op) {
        case 1: res = (cmp <= 0); break;
        case 2: res = (cmp >= 0); break;
        case 3: res = (cmp != 0); break;
        case 4: res = (cmp == 0); break;
        case 5: res = (cmp < 0);  break;
        case 6: res = (cmp > 0);  break;
    }
    return fv_num(res ? 1.0 : 0.0);
}

static void eval_cell(AsWorkbook *wb, int sheet_idx, AsCell *c)
{
    if (!c || c->type != AS_CELL_FORMULA || !c->raw) return;
    if (c->eval_state == 2) return;
    if (c->eval_state == 1) {
        c->err = AS_ERR_CIRC;
        return;
    }
    c->eval_state = 1;
    FParser fp;
    fp.wb = wb;
    fp.sheet_idx = sheet_idx;
    fp.p = (c->raw[0] == '=') ? c->raw + 1 : c->raw;

    FVal v = parse_expr(&fp);
    free(c->cached_str);
    c->cached_str = NULL;
    c->is_str_res = 0;
    c->err = v.err;
    if (v.err == AS_ERR_NONE) {
        if (v.is_str) {
            c->is_str_res = 1;
            c->cached_str = as_strdup(v.str);
            c->num_val = 0.0;
        } else {
            c->num_val = v.num;
        }
    }
    c->eval_state = 2;
}

void as_wb_recalc(AsWorkbook *wb)
{
    if (!wb) return;
    /* Reset eval_state across all sheets */
    for (int s = 0; s < wb->sheet_count; s++) {
        AsSheet *sh = wb->sheets[s];
        for (size_t i = 0; i < sh->bucket_count; i++) {
            for (AsCell *c = sh->buckets[i]; c; c = c->next) {
                c->eval_state = 0;
            }
        }
    }
    /* Evaluate all formula cells */
    for (int s = 0; s < wb->sheet_count; s++) {
        AsSheet *sh = wb->sheets[s];
        for (size_t i = 0; i < sh->bucket_count; i++) {
            for (AsCell *c = sh->buckets[i]; c; c = c->next) {
                if (c->type == AS_CELL_FORMULA && c->eval_state == 0) {
                    eval_cell(wb, s, c);
                }
            }
        }
    }
}
