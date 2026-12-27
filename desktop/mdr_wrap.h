/* What patch_wrap.py adds to the framework's VST3 wrapper (included in the middle of it: v3_t, param_t and rs_t are known). */

/* engine frames rendered beyond the next frame the host will get: what waits in the output FIFO and in the converter */
static double mdr_ahead(const v3_t *w) {
    const rs_t *r = w->rs_out;
    return r ? w->olen * r->step + (r->half ? r->len - r->pos : r->len) : 0;
}

/* a zone's start (o1_zs: "bar.beat.sixteenth") and length (o1_zl), as mdr_vst.c shows them */
static int zone_kind(const param_t *p) { const char *k = p->key; return k[0] == 'o' && k[2] == '_' && k[3] == 'z' && (k[4] == 's' || k[4] == 'l') ? k[4] : 0; }
static int mdr_zone_text(const param_t *p, double n, char *b, size_t len) {
    int k = zone_kind(p), v = (int)lround(p->min + (p->max - p->min) * clamp01(n));
    if (!k) return 0;
    if (k == 's') snprintf(b, len, "%d.%d.%d", (v - 1) / 16 + 1, (v - 1) % 16 / 4 + 1, (v - 1) % 4 + 1);
    else if (v % 16 == 0) snprintf(b, len, "%d BAR%s", v / 16, v == 16 ? "" : "S");
    else if (v % 4 == 0) snprintf(b, len, "%d BEAT%s", v / 4, v == 4 ? "" : "S");
    else snprintf(b, len, "%d/16", v);
    return 1;
}
static int mdr_zone_parse(const param_t *p, const char *s, double *n) {
    int k = zone_kind(p), a = 0, b = 1, c = 1; char u[8] = "";
    if (!k) return 0;
    double v;
    if (k == 's') { if (sscanf(s, "%d.%d.%d", &a, &b, &c) < 1) return 0; v = (a - 1) * 16 + (b - 1) * 4 + c; }
    else {
        if (sscanf(s, "%d %7s", &a, u) < 1) return 0;
        v = !strncasecmp(u, "bar", 3) ? a * 16 : !strncasecmp(u, "beat", 4) ? a * 4 : a;   /* "3/16", "3": sixteenths */
    }
    *n = clamp01((v - p->min) / (p->max - p->min));
    return 1;
}
