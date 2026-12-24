// SPDX-License-Identifier: GPL-3.0-only
// How many pixels a course gets when the graphics card is short of time.
#undef NDEBUG
#include "../Sources/SceneScale.hpp"
#include <cassert>
#include <cstdio>

namespace {
// A card that needs a fixed part and some time for every pixel.
struct Card { double fixed,pixels; double at(double scale)const{return fixed+pixels*scale*scale;} };
double run(SceneScale &scale,const Card &card,double from,double seconds) {
    double now=from;
    for(;now<from+seconds;now+=1/60.){const double used=scale.scale();scale.took(card.at(used),used,now);}
    return now;
}
}

int main() {
    {   // Enough time: nothing changes, also with single slow pictures.
        SceneScale s;
        for(int n=0;n<6000;n++)s.took(n%50?8:19,s.scale(),n/60.);
        assert(s.scale()==1 && s.changes()==0);
    }
    {   // Too much for the full size. It settles on one that fits, and stays there.
        SceneScale s;const Card card{1.5,14};
        double now=run(s,card,0,5);
        const double settled=s.scale();
        assert(settled<1 && card.at(settled)<.75*1000/60);
        const auto changes=s.changes();
        run(s,card,now,60);
        assert(s.changes()-changes<=4 && card.at(s.scale())<.75*1000/60);
    }
    {   // A very slow card goes down at once, not step by step.
        SceneScale s;const Card card{3,60};
        run(s,card,0,1);
        assert(s.scale()==.7 && s.changes()==1);
        assert(s.lowest()==.7);
    }
    {   // An easy course after a hard one gets all pixels back.
        SceneScale s;
        double now=run(s,{1.5,16},0,5);
        assert(s.scale()<1);
        run(s,{1,6},now,60);
        assert(s.scale()==1);
    }
    {   // Pictures from before a change do not count, and neither do strange times.
        SceneScale s;
        for(int n=0;n<100;n++)s.took(50,.8,n);
        for(int n=0;n<100;n++)s.took(0,1,n);
        assert(s.changes()==0);
        s.fix(.8);run(s,{3,60},0,5);
        assert(s.scale()==.8);
    }
    std::puts("Pixels for a card that is short of time: passed");
}
