// SPDX-License-Identifier: GPL-3.0-only
// The clock between the steps of the game and the pictures of the display.
#undef NDEBUG
#include "../Sources/Playback.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

namespace {
constexpr double period=.030,frame=1/60.;
struct Shown { double at,length; };         // where a picture was on the line, and how far it went

// late: by how much step n comes after its time. Pictures are drawn 12 ms before they are seen.
std::vector<Shown> play(int steps,const std::function<double(int)> &late,double pauseAfter=1e9,double pause=0,Playback::Clock *out=nullptr) {
    Playback::Line line;Playback::Clock clock;
    std::vector<double> arrivals;
    for(int n=0;n<steps;n++)arrivals.push_back(10+n*period+late(n)+(n>pauseAfter?pause:0));
    std::vector<Shown> shown;size_t next=0;double last=0;
    for(double seen=10.1;seen<arrivals.back();seen+=frame) {
        const double now=seen-.012;
        for(;next<arrivals.size() && arrivals[next]<=now;next++)clock.step(line.place(2+next*period,arrivals[next]-.001),arrivals[next]);
        const double at=clock.show(now,seen);
        shown.push_back({at,at-last});last=at;
    }
    if(out)*out=clock;
    return shown;
}
double wobble(int n){return .004*std::sin(n*2.39996);}
}

int main() {
    {   // Every picture goes on by one sixtieth of a second, although no step comes on time.
        Playback::Clock clock;
        const auto shown=play(1200,wobble,1e9,0,&clock);
        for(size_t n=120;n<shown.size();n++)assert(std::fabs(shown[n].length-frame)<.0007);
        assert(clock.behind()<.036);
        assert(!clock.waits());
    }
    {   // One step is 25 ms late. Nothing stops, nothing leaps.
        const auto shown=play(400,[](int n){return wobble(n)+(n==200?.025:0);});
        for(size_t n=120;n<shown.size();n++)assert(shown[n].length>.25*frame && shown[n].length<1.4*frame);
    }
    {   // A pause of three seconds. The picture stands still, and goes on where it was.
        const auto shown=play(400,wobble,200,3);
        int still=0;
        for(size_t n=120;n<shown.size();n++) {
            assert(shown[n].length>=0 && shown[n].length<1.4*frame);
            still+=shown[n].length<1e-6;
        }
        assert(still>170 && still<182);
        const double lag=(400-1)*period-(shown.back().at);
        assert(lag<.075);
    }
    {   // The line: steps of the game's clock where it runs, real time elsewhere, never backwards.
        Playback::Line line;
        const double start=line.place(-1,5);
        assert(std::fabs(line.place(-1,5.02)-start-.02)<1e-9);         // a menu
        const double race=line.place(0,5.05);
        assert(std::fabs(line.place(.03,5.084)-race-.03)<1e-6);        // counted, however late it was read
        assert(std::fabs(line.place(.09,5.141)-race-.09)<1e-6);        // one step was missed
        const double before=line.place(.12,5.17),again=line.place(0,5.21);
        assert(std::fabs(again-before-.04)<1e-9);                      // a new race
        assert(line.place(.03,9)-again<.031);
        assert(line.place(.03,30)-again<.14);                          // a long wait is no leap
    }
    {   // Before the first step, and after a restart.
        Playback::Clock clock;
        assert(std::isfinite(clock.show(1,1.01)));
        clock.step(3,2);
        assert(std::fabs(clock.show(2,2.01)-(3-clock.behind()))<1e-9);
        clock.restart();clock.step(1,2.1);
        assert(clock.show(2.1,2.11)<1);
    }
    std::puts("Even motion between steps of the game: passed");
}
