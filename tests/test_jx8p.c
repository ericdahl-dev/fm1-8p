/* The JX-8P tone converter on the device (firmware/jx8p.c): an APR message's 59 data bytes as a
 * patch, the same as tools/jx8p.py makes (firmware/patches.c is its output for the factory dump). */
#include "../firmware/jx8p.h"

/* every APR message's data in the factory dump, in order: the count */
static uint32_t factory_aprs(uint8_t d[][JX8P_APR_DATA], uint32_t max)
{
    static uint8_t f[8192];
    FILE *fp = fopen("data/jx8p-factory-1-32.syx", "rb");
    uint32_t n = 0, len, i;
    if (!fp)
        return 0;
    len = (uint32_t)fread(f, 1, sizeof f, fp);
    fclose(fp);
    for (i = 0; i + JX8P_APR_LEN <= len && n < max; i++)
        if (f[i] == 0xF0 && f[i + 1] == 0x41 && f[i + 2] == 0x35 && f[i + JX8P_APR_LEN - 1] == 0xF7) {
            memcpy(d[n++], f + i + 7, JX8P_APR_DATA);
            i += JX8P_APR_LEN - 1;
        }
    return n;
}

TT_TEST(jx8p_tone_converts_the_factory_dump_as_jx8p_py_does)
{
    static uint8_t d[40][JX8P_APR_DATA];
    uint32_t n = factory_aprs(d, 40), i, f, off = 0;
    TT_CHECK_EQ(n, PATCH_COUNT);
    for (i = 0; i < n && i < PATCH_COUNT; i++) {
        patch t;
        jx8p_tone(d[i], &t);
        if (strcmp(t.name, PATCHES[i].name) != 0) {
            printf("    tone %u: name \"%s\", not \"%s\"\n", (unsigned)i + 1, t.name, PATCHES[i].name);
            off++;
        }
        for (f = 0; f < PATCH_FIELD_COUNT; f++)
            if (t.v[f] != PATCHES[i].v[f]) {
                if (off < 12)
                    printf("    tone %u field %u: %d, not %d\n", (unsigned)i + 1, (unsigned)f,
                           (int)patch_value(&t, (patch_field)f), (int)patch_value(&PATCHES[i], (patch_field)f));
                off++;
            }
    }
    TT_CHECK_EQ(off, 0);
}

/* a tone named by the 10 bytes n, the rest the factory tone 1's: its name as converted */
static const char *named(const char *n, char *out)
{
    static uint8_t d[40][JX8P_APR_DATA];
    patch t;
    if (factory_aprs(d, 40) != PATCH_COUNT)
        return "(no factory dump)";
    memcpy(d[0], n, 10);
    jx8p_tone(d[0], &t);
    memcpy(out, t.name, sizeof t.name);
    return out;
}

/* A dump's names are not the factory's: a NUL inside, lower case, spaces at the start, bytes past
 * 7 bits. A name keeps what the display font draws, upper case, trimmed. */
TT_TEST(jx8p_tone_names_keep_what_the_font_draws_in_upper_case)
{
    char n[PATCH_NAME_MAX + 1u];
    TT_CHECK(strcmp(named("GARLAND\0E ", n), "GARLAND E") == 0);
    TT_CHECK(strcmp(named(" INIT     ", n), "INIT") == 0);
    TT_CHECK(strcmp(named("soft pad 2", n), "SOFT PAD 2") == 0);
    TT_CHECK(strcmp(named("A\x7f\xff\x01" "B-C.  ", n), "A   B-C.") == 0);
    TT_CHECK(strcmp(named("          ", n), "") == 0);
    TT_CHECK(strcmp(named("\0\0\0\0\0\0\0\0\0\0", n), "") == 0);
    TT_CHECK(strcmp(named("ABCDEFGHIJ", n), "ABCDEFGHIJ") == 0);
}

static void run_jx8p_tests(void)
{
    TT_RUN(jx8p_tone_converts_the_factory_dump_as_jx8p_py_does);
    TT_RUN(jx8p_tone_names_keep_what_the_font_draws_in_upper_case);
}
