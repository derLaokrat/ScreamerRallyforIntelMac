// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>

// A picture has to be ready every sixtieth of a second. On a 4K screen a course
// with a lot in view may ask too much of a card, and one that works all the time
// makes a laptop hot and loud: it shall have a rest between two pictures. So the
// course gets fewer pixels, while letters and instruments stay as sharp as ever. Every surface
// changes a little with the number of its pixels, so that never happens while
// somebody looks at them: the scale waits for a cut, which is another camera or
// another race. Only when the card falls behind for good, it steps down at once.
class SceneScale {
public:
    static constexpr double steps[5]={1,.9,.8,.7,.6};   // of the width and the height
    static constexpr double full=.60, room=.46, late=1.02;      // of the time for one picture

    double scale()const{return fixed>0?fixed:steps[step];}
    double lowest()const{return steps[deepest];}
    uint64_t changes()const{return changed;}
    void fix(double scale){fixed=std::clamp(scale,.25,1.);}

    // What the card needed for a picture, in milliseconds, and the scale of that one.
    void took(double ms,double drawn) {
        if(fixed>0 || drawn!=steps[step] || !(ms>0) || ms>1000)return;
        if(seen++<8)return;                             // the first ones after a change say little
        mean=seen==9?ms:mean+(ms-mean)*.04;
        if(seen>=90 && mean>late*budget && step+1<count)change(step+1);
    }
    // The next picture has nothing in common with the last one.
    void cut() {
        if(fixed>0 || seen<120)return;
        int next=step;
        while(next+1<count && expected(next)>full*budget)next++;
        if(next==step && step>0 && expected(step-1)<room*budget)next--;
        if(next!=step)change(next);
    }
private:
    // A part of the work does not depend on the number of pixels.
    double expected(int at)const{
        const double fewer=steps[at]*steps[at]/(steps[step]*steps[step]);
        return mean*(.15+.85*fewer);
    }
    void change(int next){step=next;seen=0;changed++;deepest=std::max(deepest,step);}
    static constexpr double budget=1000/60.;
    static constexpr int count=(int)(sizeof(steps)/sizeof(*steps));
    double fixed=0,mean=0;
    int step=0,deepest=0,seen=0;
    uint64_t changed=0;
};
