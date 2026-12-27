// Independent of the image corpus. Check every Main-profile level, prefix
// context and Rice parameter against the iterative Gen 2.2 code length.
#include "parallel.inc"
#include <cstdio>

int main() {
    const int prices[512] = {};
    unsigned cases = 0;
    for (unsigned base = 1; base <= 3; ++base) {
        const unsigned c1 = base == 1 ? C1FLAG_NUMBER : 0;
        const unsigned c2 = base == 2 ? C2FLAG_NUMBER : 0;
        for (unsigned rice = 0; rice <= 4; ++rice) {
            for (unsigned level = 1; level <= 32767; ++level) {
                unsigned bits = 1; // sign, context prices are zero
                if (level >= base) {
                    unsigned symbol = level - base;
                    const unsigned prefix = COEF_REMAIN_BIN_REDUCTION;
                    if (symbol < (prefix << rice)) {
                        bits += (symbol >> rice) + 1 + rice;
                    } else {
                        symbol -= prefix << rice;
                        unsigned length = rice;
                        while (symbol >= (1u << length)) {
                            symbol -= 1u << length;
                            ++length;
                        }
                        bits += prefix + length + 1 - rice + length;
                    }
                }
                const int rate = getICRateInt(prices+276,prices+324,prices,level,0,0,rice,c1,c2,false,15);
                if (rate != int(bits << 15)) {
                    std::fprintf(stderr,"Rice mismatch base=%u rice=%u level=%u\n",base,rice,level);
                    return 1;
                }
                ++cases;
            }
        }
    }
    std::printf("PASS %u Rice rates\n", cases);
}
