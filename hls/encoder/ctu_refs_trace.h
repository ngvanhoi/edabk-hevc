// Used only by the instrumented copy of Gen 2.2. Write the model's actual
// canvas before RDO and the chosen, pre-DBF reconstruction after RDO.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace ctu_trace {
inline bool replay() { return std::getenv("EDABK_REF_REPLAY") != nullptr; }

inline std::FILE* stream() {
    static auto f = replay() ? std::fopen("rtl.refs","r") : std::fopen("model.vec","w");
    if (!f) throw std::runtime_error("Cannot open CTU reference trace");
    return f;
}

template<class Canvas>
void border(Canvas canvas, unsigned c, unsigned x, unsigned y, unsigned w, unsigned h) {
    auto f = stream();
    if (!c && !replay()) {
        if (!x && !y) std::fprintf(f,"%u %u\n",w,h);
        std::fprintf(f,"%u %u %u %u\n",x,y,w-x<64?w-x:64,h-y<64?h-y:64);
    }
    unsigned n = c ? 32 : 64;
    if (canvas.width != 2*n+1 || canvas.height != n+1)
        throw std::runtime_error("Unexpected stream canvas");
    for (unsigned i=0; i<=2*n; ++i) {
        unsigned word = canvas.at(i,0) | ((i<=n ? canvas.at(0,i) : 0) << 8);
        if (!replay()) std::fprintf(f,"%04x\n",word);
        else {
            unsigned actual;
            if (std::fscanf(f,"%x",&actual)!=1 || actual!=word)
                throw std::runtime_error("Missing or incorrect RTL reference");
            canvas.at(i,0) = actual & 255;
            if (i<=n) canvas.at(0,i) = actual >> 8;
        }
    }
}

template<class Block>
void pixels(Block block, unsigned w, unsigned h) {
    if (replay()) return;
    for (unsigned y=0; y<h; ++y) {
        for (unsigned x=0; x<w; x+=4) {
            unsigned word=0;
            for (unsigned i=0; i<4 && x+i<w; ++i)
                word |= unsigned(block.at(x+i,y)) << (8*i);
            std::fprintf(stream(),"%08x\n",word);
        }
    }
}
}
