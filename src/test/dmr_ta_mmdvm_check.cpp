/* The talker alias as MMDVMHost puts it on the air, for src/test/dmr_ta_test.c to read (needs ref/MMDVMHost):
 *   ./dmr_ta_mmdvm_check | ./dmr_ta_test mmdvm
 * Each text goes through MMDVMHost's own classes, as in CDMRSlot::setNetTalkerAlias: CDMRTA::encode -> header and blocks,
 * each as an LC (FLCO 4..7, FID 0) -> CDMREmbeddedData -> the four 32-bit fragments in voice bursts B..E. One line per
 * block: block number, blocks of this text, the 128 embedded bits (hex, as sent), a tab, the text. */
#include <cstdio>
#include <cstring>
#include <string>
#include "DMRTA.h"
#include "DMRLC.h"
#include "DMREmbeddedData.h"

int main()
{
    static const char *texts[] = {
        "D", "DL1ABC", "DL1ABC Alex", "DB2OE Dennis", "DL1ABC Alexander", "DL1ABC Alexander Berlin",
        "DL1ABC Alexander Berlin JO62QMx", "2E0ABC Sam", "!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}",
        "DL1ABC J\xC3\xB6rg", "DB2OE M\xC3\xBC\xC3\x9Fig K\xC3\xB6ln", "\xC3\x84\xC3\x96\xC3\x9C\xC3\xA4\xC3\xB6\xC3\xBC\xC3\x9F 27 Zeichen lang.."
    };
    for (unsigned t = 0; t < sizeof texts / sizeof texts[0]; t++) {
        unsigned char blocks[28];
        unsigned count = CDMRTA::encode(texts[t], blocks);
        if (count == 0U) { fprintf(stderr, "MMDVMHost does not send \"%s\"\n", texts[t]); return 1; }
        for (unsigned i = 0; i < count; i++) {
            unsigned char lc[9];
            lc[0] = (unsigned char)(0x04U + i); lc[1] = 0x00U;
            memcpy(lc + 2, blocks + 7 * i, 7);
            CDMREmbeddedData emb;
            emb.setLC(CDMRLC(lc));
            printf("%u %u ", i, count);
            for (unsigned char n = 1; n <= 4; n++) {
                unsigned char burst[33];
                memset(burst, 0, sizeof burst);
                emb.getData(burst, n);
                printf("%X%02X%02X%02X%X", burst[14] & 0x0F, burst[15], burst[16], burst[17], burst[18] >> 4);
            }
            printf("\t%s\n", texts[t]);
        }
    }
    return 0;
}
