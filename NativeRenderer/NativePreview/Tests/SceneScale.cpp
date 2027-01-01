// SPDX-License-Identifier: GPL-3.0-only
// How many pixels a course gets when the graphics card is short of time.
#undef NDEBUG
#include "../Sources/SceneScale.hpp"
#include <cassert>
#include <cstdio>

namespace {
// A card that needs a fixed part and some time for every pixel.
struct Card { double fixed,pixels; double at(double scale)const{return fixed+pixels*scale*scale;} };
void run(SceneScale &scale,const Card &card,int pictures) {
    for(int n=0;n<pictures;n++){const double used=scale.scale();scale.took(card.at(used),used);}
}
}

int main() {
    {   // Enough time: nothing changes, neither at a cut nor after single slow pictures.
        SceneScale s;
        for(int n=0;n<6000;n++){s.took(n%50?8:19,s.scale());if(n%500==0)s.cut();}
        assert(s.scale()==1 && s.changes()==0);
    }
    {   // A little too slow: nobody sees a change before the next cut. Then it fits.
        SceneScale s;const Card card{1.5,13};
        run(s,card,6000);
        assert(s.scale()==1 && s.changes()==0);
        s.cut();
        assert(s.scale()<1 && card.at(s.scale())<.6*1000/60);
        for(int n=0;n<20;n++){run(s,card,300);s.cut();}
        assert(s.changes()==1);
    }
    {   // Too slow: it steps down while driving, within half a second and in one go, and then stays.
        SceneScale s;const Card card{3,20};
        run(s,card,31);
        assert(s.scale()<1 && card.at(s.scale())<.92*1000/60 && s.changes()==1);
        run(s,card,6000);
        assert(s.changes()==1);
    }
    {   // The same when the pictures come just in time, or just too late.
        SceneScale s;const Card card{2,14};
        run(s,card,200);
        assert(s.scale()==.9 && s.changes()==1 && card.at(.9)<.85*1000/60);
    }
    {   // An easy course after a hard one gets its pixels back, one step at every cut.
        SceneScale s;
        run(s,{3,40},3000);
        assert(s.scale()==.6 && s.lowest()==.6);
        for(int n=0;n<4;n++){run(s,{1,6},300);s.cut();}
        assert(s.scale()==1);
    }
    {   // Pictures from before a change do not count, and neither do strange times.
        SceneScale s;
        for(int n=0;n<500;n++)s.took(50,.8);
        for(int n=0;n<500;n++)s.took(0,1);
        s.cut();assert(s.changes()==0);
        s.fix(.8);run(s,{3,60},500);s.cut();
        assert(s.scale()==.8);
    }
    std::puts("Pixels for a card that is short of time: passed");
}
