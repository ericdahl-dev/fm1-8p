/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The text helpers (firmware/text.h, #451): figures from ui_seq.c's put_u and put_s (lines 445, 459) at
 * main b3e5ad7, the one copy of the three that wrote the NUL: the digits or the string, a NUL after them,
 * and the NUL's place returned. */
#include "../firmware/text.h"

TT_TEST(text_put_u_writes_the_decimal_digits_and_a_nul)
{
    static const struct { uint32_t v; const char *want; } c[] = {
        {0u, "0"}, {9u, "9"}, {10u, "10"}, {4294967295u, "4294967295"}};
    for (uint32_t i = 0; i < sizeof c / sizeof c[0]; i++) {
        char s[12];
        memset(s, 'x', sizeof s);
        char *end = put_u(s, c[i].v);
        TT_CHECK(strcmp(s, c[i].want) == 0);
        TT_CHECK(end == s + strlen(c[i].want));
        TT_CHECK_EQ(*end, 0);
    }
}

TT_TEST(text_put_s_copies_the_string_and_a_nul)
{
    char s[8];
    memset(s, 'x', sizeof s);
    char *end = put_s(s, "");
    TT_CHECK(end == s);
    TT_CHECK_EQ(*end, 0);
    memset(s, 'x', sizeof s);
    end = put_s(s, "PTN ");
    TT_CHECK(strcmp(s, "PTN ") == 0);
    TT_CHECK(end == s + 4);
    TT_CHECK_EQ(*end, 0);
}

/* The helpers chain: each one's end is the next one's start, as the callers build a line. */
TT_TEST(text_helpers_chain)
{
    char s[16];
    memset(s, 'x', sizeof s);
    *put_u(put_s(s, "IMPORTED "), 32u) = 0;
    TT_CHECK(strcmp(s, "IMPORTED 32") == 0);
}

static void run_text_tests(void)
{
    TT_RUN(text_put_u_writes_the_decimal_digits_and_a_nul);
    TT_RUN(text_put_s_copies_the_string_and_a_nul);
    TT_RUN(text_helpers_chain);
}
