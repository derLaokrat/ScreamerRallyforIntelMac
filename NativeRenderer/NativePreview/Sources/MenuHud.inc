// SPDX-License-Identifier: GPL-3.0-only
// The system's side of the menus: the paintings of the courses behind the pages.
// MenuHud.hpp decides what goes where.
#include "MenuHud.hpp"


// Match the structures of the same names in World.metal.
struct MenuPainting { float4 part,look; };      // rows of the painting and its shape; brightness, drift from -1 to 1, 0 without one
struct MenuBackdrop { float4 view;MenuPainting now,before; };      // aspect of the screen, share of the new painting

struct MenuPages {
    RaceHudCanvas canvas;
    struct Behind { id<MTLTexture> art=nil;MenuPainting painting={}; } now,before;
    double changed=0,last=0,marker=-1,started=0,opened=0,drawn=0;
    std::string marked,open;
    NSString *wanted=nil;
    uint64_t parts=0;

    // The sky of a course, darker than above the course by day. For the stadium a look into its hall.
    static MenuPainting painting(int track,bool bright,id<MTLTexture> art) {
        MenuPainting p;
        const float inset=.01f,height=1-2*inset;
        p.part=(float4){inset,height,(float)art.width/(art.height*height),track==6?.7f:.6f};
        p.look=(float4){track==6?.95f:bright?.78f:.92f,0,1,0};
        return p;
    }
    void show(id<MTLTexture> art,MenuPainting next) {
        before=now;now={art,next};changed=nowSeconds();
    }

    // The marker of a list needs a moment for its way.
    double follow(const MenuHud::Values &v) {
        const int aim=v.rows.empty() || v.upper?v.choice:v.selected;
        const std::string list=v.screen+v.title+std::to_string(v.rows.size())+"/"+std::to_string(v.choices.size())+(v.upper?"^":"");
        const double time=nowSeconds(),gone=time-last;last=time;
        if(aim<0 || list!=marked || marker<0 || gone>.5)marker=aim;
        else marker+=(aim-marker)*(1-exp(-gone/.045));
        marked=list;
        return marker;
    }

    MenuBackdrop backdrop(float aspect) {
        const float share=before.art?(float)std::clamp((nowSeconds()-changed)/.35,0.,1.):1.f;
        if(share>=1)before={};
        MenuBackdrop u={(float4){aspect,share,0,0},now.painting,before.painting};
        // From one side to the other and back in five minutes.
        u.now.look.y=u.before.look.y=(float)sin(nowSeconds()*2*M_PI/300);
        if(!now.art)u.now.look.z=0;
        if(!before.art)u.before.look.z=0;
        return u;
    }

    MenuHud::Page paint(MenuHud::Values v,float width,float height) {
        if(!started)started=nowSeconds();
        const double time=nowSeconds();
        v.time=time-started;v.at=follow(v);
        // The wreath of a first place grows when its page opens.
        if(v.screen+v.title!=open || time-drawn>.5){open=v.screen+v.title;opened=time;}
        drawn=time;v.laurel=std::clamp((time-opened-.2)/.9,0.,1.);
        auto page=MenuHud::paint(v,canvas.sheet,width,height);
        parts=page.quads.size();
        return page;
    }
};
