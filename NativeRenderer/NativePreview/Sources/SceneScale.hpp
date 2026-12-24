// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>

// A picture has to be ready every sixtieth of a second. On a 4K screen a course
// with a lot in view may ask too much of a card. A picture that comes too late
// is worse than a slightly softer one: then the course gets fewer pixels, while
// letters and instruments stay as sharp as ever.
class SceneScale {
public:
    static constexpr double steps[4]={1,.9,.8,.7};      // of the width and the height
    static constexpr double full=.75, room=.60;         // of the time for one picture

    double scale()const{return fixed>0?fixed:steps[step];}
    double lowest()const{return steps[deepest];}
    uint64_t changes()const{return changed;}
    void fix(double scale){fixed=std::clamp(scale,.25,1.);}

    // What the card needed for a picture, in milliseconds, and the scale of that one.
    void took(double ms,double drawn,double now) {
        if(fixed>0 || drawn!=steps[step] || !(ms>0) || ms>1000)return;
        if(seen++<4)return;                             // the first ones after a change say little
        mean=seen==5?ms:mean+(ms-mean)*.06;
        if(seen<24)return;
        if(mean>full*budget && step<3) {
            int next=step+1;
            while(next<3 && expected(next)>full*budget)next++;
            // What was too much before is too much for a while.
            if(now-raised<15)patience=std::min(patience*2,240.);
            change(next,now);
            deepest=std::max(deepest,step);
        }else if(step>0 && expected(step-1)<room*budget && now-lowered>patience){
            change(step-1,now);raised=now;
        }
    }
private:
    // A part of the work does not depend on the number of pixels.
    double expected(int at)const{
        const double fewer=steps[at]*steps[at]/(steps[step]*steps[step]);
        return mean*(.15+.85*fewer);
    }
    void change(int next,double now){
        if(next>step)lowered=now;
        step=next;seen=0;changed++;
    }
    double budget=1000/60.,fixed=0,mean=0;
    double raised=-1e9,lowered=-1e9,patience=5;
    int step=0,deepest=0,seen=0;
    uint64_t changed=0;
};
