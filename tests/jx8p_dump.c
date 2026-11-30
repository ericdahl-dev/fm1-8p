/* tests/test_jx8p_parity.sh's side of the device converter: tones on stdin (59 data bytes each,
 * an APR message's), one line out each: the name, then every patch field in patch_field order. */
#include <stdio.h>
#include "../firmware/jx8p.h"

int main(void)
{
    uint8_t d[JX8P_APR_DATA];
    while (fread(d, 1, sizeof d, stdin) == sizeof d) {
        patch t;
        uint32_t f;
        jx8p_tone(d, &t);
        printf("%s|", t.name);
        for (f = 0; f < PATCH_FIELD_COUNT; f++)
            printf(" %d", (int)patch_value(&t, (patch_field)f));
        printf("\n");
    }
    return 0;
}
