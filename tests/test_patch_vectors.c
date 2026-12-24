/* The patch test vectors (tests/vectors/records.txt, #494): records other programs read too, each with the
 * name and the values it loads as. The values come from tools/params.py and tools/jx8p.py, not from the codec. */
#include "../firmware/patch_codec.h"

static uint32_t pv_hex(const char *s, uint8_t *b, uint32_t max)
{
    uint32_t n = 0;
    unsigned x;
    while (n < max && sscanf(s, "%2x", &x) == 1) b[n++] = (uint8_t)x, s += 2;
    return n;
}

static int pv_param(const char *name)
{
    int id;
    for (id = 0; id < FM_PARAM_COUNT; id++)
        if (strcmp(fm_param_info_get((uint16_t)id)->name, name) == 0) return id;
    return -1;
}

/* Every record loads with its name and its values; a param a vector doesn't list, at its default. */
TT_TEST(patch_vectors_load_as_they_say)
{
    static store_patch p;
    static uint8_t rec[PATCH_REC_BYTES + 1u];
    static int32_t want[FM_PARAM_COUNT];
    static char line[1024], id[64], key[64];
    FILE *f = fopen("tests/vectors/records.txt", "r");
    uint32_t n = 0, records = 0, names = 0, hexes = 0, ends = 0, i;
    int bad = 0, v;
    TT_CHECK(f != NULL);
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        if (sscanf(line, "record %63s", id) == 1) {
            records++;
            for (i = 0; i < FM_PARAM_COUNT; i++) want[i] = fm_param_info_get((uint16_t)i)->def;
        } else if (strncmp(line, "hex ", 4) == 0) {
            hexes++;
            n = pv_hex(line + 4, rec, sizeof rec);
            memset(&p, 0x55, sizeof p);
            if (n != rec[0] || store_decode(rec, n, &p) != 0) bad++, printf("  %s: refused\n", id);
        } else if (strncmp(line, "name ", 5) == 0) {
            names++;
            if (strcmp(p.name, line + 5) != 0) bad++, printf("  %s: name \"%s\"\n", id, p.name);
        } else if (strcmp(line, "end") == 0) {
            ends++;
            for (i = 0; i < FM_PARAM_COUNT; i++)
                if (p.v[i] != want[i])
                    bad++, printf("  %s: %s %d, not %d\n", id, fm_param_info_get((uint16_t)i)->name, (int)p.v[i], (int)want[i]);
        } else if (sscanf(line, "%63s %d", key, &v) == 2 && pv_param(key) >= 0) {
            want[pv_param(key)] = v;
        } else {
            bad++, printf("  %s: what is \"%s\"?\n", id, line);
        }
    }
    fclose(f);
    TT_CHECK_EQ(bad, 0);
    TT_CHECK(records >= 40u);                   /* the first ones: 32 factory tones and 8 more */
    TT_CHECK_EQ(names, records);
    TT_CHECK_EQ(hexes, records);
    TT_CHECK_EQ(ends, records);
}

static void run_patch_vectors_tests(void)
{
    TT_RUN(patch_vectors_load_as_they_say);
}
