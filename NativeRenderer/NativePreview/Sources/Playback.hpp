// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

// The game takes a step every 30 ms by its own clock. The steps reach the app a
// little early or late, because each of them is a different amount of work, and
// the display asks for pictures at times of its own. Showing every step for the
// time at which it came would make cars pulse. So the app has a clock between
// the two: it follows the game's time just behind the newest step, and makes up
// for early and late ones by running a touch faster or slower.
namespace Playback {

// The game's time as one line that never stops or jumps, in seconds. It adds up
// the steps of the game's clock, and takes real time where there is none: in
// menus, while a race loads, and behind a pause.
class Line {
public:
    // clock: of the game, below zero without one. taken: when it was read.
    double place(double clock,double taken) {
        if(begun){
            const double step=clock-lastClock,gone=taken-lastTaken;
            const bool counted=clock>=0 && lastClock>=0 && step>.004 && step<.12;
            now+=counted?step:std::clamp(gone,0.,.1);
        }
        begun=true;lastClock=clock;lastTaken=taken;
        return now;
    }
private:
    bool begun=false;
    double now=0,lastClock=-1,lastTaken=0;
};

class Clock {
public:
    // Nobody knows what comes after the newest step. When the next one is
    // overdue, a picture can still carry on along the way that everything has
    // taken so far: for one more step, slower towards its end.
    static constexpr double reach=1;

    // A new step has arrived: its place on the line, and the time.
    void step(double line,double time) {
        if(known && line<=newest)return;
        // Behind a pause nothing was late.
        if(known && time-arrived<.2){
            const double late=newest+(time-arrived)-line,length=line-newest;
            // Quick to learn that steps come late, slow to forget it.
            lateness=late>lateness?std::min(late,.030):lateness+(std::max(late,0.)-lateness)*.01;
            if(length<.045)period+=(length-period)*.05;
        }
        newest=line;arrived=time;known=true;
    }
    // The place on the line for a picture that is drawn now and seen at shown.
    double show(double time,double shown) {
        const double wanted=behind(),gone=shown-lastShown;
        const double head=newest+std::clamp(time-arrived,0.,.1);    // where the game should be by now
        double ahead=head-at;
        if(!running || gone<=0 || gone>.25 || std::fabs(ahead-wanted)>.15){
            at=head-wanted;running=true;
        }else {
            const double off=ahead-wanted;
            rate=off<-.015?.80:off>.040?1.25:1+std::clamp(off*1.5,-.04,.04);
            const double beyond=(at-newest)/(reach*period);
            at+=gone*rate*std::clamp(1.25-beyond,.25,1.);
        }
        const double end=newest+reach*period;
        starved=at>end;
        at=std::min(at,end);
        lastShown=shown;
        return at;
    }
    void restart(){known=running=starved=false;rate=1;}
    double behind()const{return period+lateness-.003;}
    double speed()const{return rate;}
    bool waits()const{return starved;}      // the next step is overdue, and the picture stands still
private:
    bool known=false,running=false,starved=false;
    double newest=0,arrived=0,period=.030,lateness=.006;
    double at=0,lastShown=0,rate=1;
};

} // namespace Playback
