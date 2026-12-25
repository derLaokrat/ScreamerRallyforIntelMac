// SPDX-License-Identifier: GPL-3.0-only
// The hall around the stadium course: stands on two tiers, boxes between them,
// a vaulted roof on trusses. The original had only darkness there. The arena is
// a long rectangle with one round end; everything here is measured from its
// middle, in meters. World.metal draws the people row by row. Nothing of the
// system here.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace RallyHall {
constexpr float unitsPerMeter=355;              // so that people fit the cars, which are 1.76 meters wide and 1.44 high

// What a surface shows. Each but the stand repeats its picture.
enum Look { Stand, Boxes, Panels, Concrete, Lamps, Ribs, Band, Truss, Flood, Screen, Rail, Looks };

// The same numbers as a corner of a course. A stand uses the last six in its
// own way: along, up and back in meters from the first row of its piece; the
// direction of along, as long as the picture is stretched; and a number of its
// own, and .25 more than the share it widens with each meter to the back.
struct Corner { float x,y,z,u,v,r,g,b,a; };
struct Hall {
    std::vector<Corner> corners;
    std::array<std::vector<uint32_t>,Looks> faces;
};

// ---- a stand, as in World.metal
constexpr int rows=17;
constexpr float rise=.49f,depth=.80f;           // from one row to the next
constexpr float above=1.49f,below=.583f;        // of its strip, from the upper edge of its seats
constexpr float width=12.44f;                   // of one picture

// ---- the plan
constexpr float ground=-.41f,lower=3.2f,upper=24;       // the first seats of each tier
constexpr float walk=16,overhang=12.6f,back=27.4f;      // from the first row to the wall, to the upper tier, and to the end of it
constexpr float landing=10.6f,ledge=21.6f;              // where the wall with the boxes begins and ends

struct Spot { float x,z; };
inline Spot operator+(Spot a,Spot b){return {a.x+b.x,a.z+b.z};}
inline Spot operator-(Spot a,Spot b){return {a.x-b.x,a.z-b.z};}
inline Spot operator*(Spot a,float by){return {a.x*by,a.z*by};}
inline float dot(Spot a,Spot b){return a.x*b.x+a.z*b.z;}
inline float length(Spot a){return std::sqrt(dot(a,a));}
inline Spot mix(Spot a,Spot b,float t){return a+(b-a)*t;}

// The vault: 0 in its middle and 1 at the edge, and how high it is.
inline float outward(Spot p){return std::pow(std::pow(std::fabs(p.x+16)/258,4.5f)+std::pow(std::fabs(p.z)/170,4.5f),1/4.5f);}
inline float roofAt(Spot p){return 43+27*(1-std::pow(std::min(outward(p),1.15f),2.2f));}

// The front of a stand in pieces, and from each joint the way to the back.
struct Run {
    std::vector<Spot> front,out;
    size_t pieces()const {return front.size()-1;}
    Spot at(size_t joint,float deep)const {return front[joint]+out[joint]*deep;}
};
inline Run runAlong(std::vector<Spot> front,Spot middle) {
    Run run;run.front=std::move(front);
    const size_t last=run.pieces();
    const auto outside=[&](size_t n){
        const Spot along=run.front[n+1]-run.front[n],side=Spot{along.z,-along.x}*(1/length(along));
        return dot(side,run.front[n]-middle)>0?side:side*-1.f;
    };
    for(size_t n=0;n<=last;n++){
        const Spot sum=outside(n?n-1:0)+outside(std::min(n,last-1));
        run.out.push_back(sum*(2/dot(sum,sum)));        // a meter back is a meter from both pieces
    }
    return run;
}
// All around but for the two corners on the right: a side, the round end, the main stand.
constexpr int sidePieces=23,endPieces=35,rightPieces=17;
inline Run longRun() {
    const Spot middle={-113,.5f};const float across=133,deep=142,side=282;
    std::vector<Spot> front;
    for(int n=0;n<sidePieces;n++)front.push_back({middle.x+side-side*n/sidePieces,middle.z-deep});
    // Pieces of the same length along the ellipse.
    std::vector<Spot> fine;std::vector<float> way={0};
    for(int n=0;n<=2000;n++){
        const float angle=(float)M_PI*n/2000;
        fine.push_back({middle.x-across*std::sin(angle),middle.z-deep*std::cos(angle)});
        if(n)way.push_back(way.back()+length(fine[(size_t)n]-fine[(size_t)n-1]));
    }
    for(int n=0;n<endPieces;n++){
        const float wanted=way.back()*n/endPieces;
        const auto k=(size_t)std::clamp<ptrdiff_t>(std::upper_bound(way.begin(),way.end(),wanted)-way.begin(),1,(ptrdiff_t)way.size()-1);
        front.push_back(mix(fine[k-1],fine[k],(wanted-way[k-1])/std::max(way[k]-way[k-1],1e-6f)));
    }
    for(int n=0;n<=sidePieces;n++)front.push_back({middle.x+side*n/sidePieces,middle.z+deep});
    return runAlong(std::move(front),{-20,0});
}
inline Run rightRun() {
    std::vector<Spot> front;
    for(int n=0;n<=rightPieces;n++)front.push_back({214,107-214.f*n/rightPieces});
    return runAlong(std::move(front),{-20,0});
}
// Where the upper tier gives way to a bare wall, for the large banners of the course.
inline bool bareLong(int piece){return (piece>=4 && piece<9) || (piece>=14 && piece<19) || (piece>=32 && piece<48);}
inline bool bareRight(int piece){return piece>=6 && piece<11;}

// Where these banners hang, and which way they look. A frame waits for each.
struct Mount { Spot place,facing;float height; };
constexpr float bannerWide=23.8f,bannerTall=8.6f;
inline std::vector<Mount> mounts() {
    std::vector<Mount> all;
    const Run around=longRun(),right=rightRun();
    const auto hang=[&](const Run &run,float joint){
        const auto n=std::min((size_t)joint,run.pieces()-1);const float t=joint-(float)n;
        const Spot place=mix(run.at(n,walk-1.2f),run.at(n+1,walk-1.2f),t),out=mix(run.out[n],run.out[n+1],t);
        all.push_back({place,out*(-1/length(out)),20.5f});
    };
    for(int n=0;n<6;n++)hang(around,32+(n+.5f)*16/6);
    for(float joint:{5.25f,7.75f,15.25f,17.75f})hang(around,joint);
    for(float joint:{7.25f,9.75f})hang(right,joint);
    return all;
}

class Builder {
    struct Point { float x,y,z; };
    Hall hall;
    uint32_t state=2611;                                // one hall for everybody
    // One of so many kinds, always the same ones in the same order.
    int chance(int kinds){state=state*1664525u+1013904223u;return (int)(state>>16)%kinds;}

    static Point at(Spot s,float y){return {s.x,y,s.z};}
    static Corner corner(Point p,float u,float v,float light){return {p.x,p.y,p.z,u,v,light,light,light,1};}
    // Four corners around a surface. It faces the place that sees it.
    void quad(Look look,std::array<Corner,4> c,Point seen,bool both=false){
        // The diagonals tell the direction even where two corners meet.
        const float ax=c[2].x-c[0].x,ay=c[2].y-c[0].y,az=c[2].z-c[0].z,bx=c[3].x-c[1].x,by=c[3].y-c[1].y,bz=c[3].z-c[1].z;
        const float facing=(ay*bz-az*by)*(seen.x-c[0].x)+(az*bx-ax*bz)*(seen.y-c[0].y)+(ax*by-ay*bx)*(seen.z-c[0].z);
        if(facing<0)std::swap(c[1],c[3]);
        const auto first=(uint32_t)hall.corners.size();
        for(Corner corner:c){corner.x*=unitsPerMeter;corner.y*=unitsPerMeter;corner.z*=unitsPerMeter;hall.corners.push_back(corner);}
        for(uint32_t n:{0u,1u,2u,0u,2u,3u})hall.faces[look].push_back(first+n);
        if(both)for(uint32_t n:{0u,2u,1u,0u,3u,2u})hall.faces[look].push_back(first+n);
    }
    // An upright surface from one place to another. Its picture is so wide and
    // high, begins at start, and ends at the height top. Light goes from below to above.
    struct Wall { Look look;float wide,tall,start,top; };
    void wall(const Wall &w,Spot from,Spot to,float low,float high,float lightLow,float lightHigh,Point seen={-10,12,0},float highTo=0){
        if(highTo==0)highTo=high;
        const float end=w.start+length(to-from)/w.wide;const auto v=[&](float y){return (w.top-y)/w.tall;};
        quad(w.look,{corner(at(from,low),w.start,v(low),lightLow),corner(at(to,low),end,v(low),lightLow),corner(at(to,highTo),end,v(highTo),lightHigh),corner(at(from,high),w.start,v(high),lightHigh)},seen);
    }
    // A pillar in front of a wall: its face and two sides. Out points away from the arena.
    void pillar(Spot foot,Spot out,float half,float deep,float low,float high,float light){
        const Spot along={-out.z,out.x};const Wall w={Concrete,8,8,.13f*chance(7),high};
        const Spot left=foot-along*half,right=foot+along*half,behind=out*deep,inside=foot-out*30.f;
        wall(w,left,right,low,high,light*.7f,light,at(inside,low));
        wall(w,left,left+behind,low,high,light*.45f,light*.7f,at(left-along*9.f,low));
        wall(w,right,right+behind,low,high,light*.45f,light*.7f,at(right+along*9.f,low));
    }
    // A bare wall up to the roof, dark where it meets something and where the lamps do not reach.
    void bareWall(Spot from,Spot to,float low,float start){
        const Wall w={Ribs,24,24,start,low};
        wall(w,from,to,low,low+3,.55f,.95f);wall(w,from,to,low+3,30,.95f,.72f);
        wall(w,from,to,30,roofAt(from)+.6f,.72f,.34f,{-10,12,0},roofAt(to)+.6f);
    }

    void people(const Run &run,size_t n,float back0,float first){
        const Spot along=(run.front[n+1]-run.front[n])*(1/length(run.front[n+1]-run.front[n]));
        // Each piece begins at the depth of its tier, and is wider there already.
        const Spot left=run.at(n,back0),right=run.at(n+1,back0),middle=mix(left,right,.5f);
        const float real=length(right-left),wider=(dot(run.out[n+1],along)-dot(run.out[n],along))/real,stretch=width/real;
        const float own=(float)chance(256)+.25f+std::clamp(wider,0.f,.5f);       // decides who sits where
        const auto place=[&](bool end,float deep,float up){
            const Spot s=(end?right:left)+run.out[n+(end?1:0)]*deep;
            return Corner{s.x,first+up,s.z,dot(s-middle,along)*stretch,up,deep,along.x*stretch,along.z*stretch,own};
        };
        const float deep=rows*depth,high=rows*rise+above;
        const Spot before=run.front[n]-run.out[n]*60.f;
        quad(Stand,{place(false,0,-below),place(true,0,-below),place(true,0,above),place(false,0,above)},at(before,first));
        quad(Stand,{place(false,0,above),place(true,0,above),place(true,deep,high),place(false,deep,high)},at(before,first+30));
    }
    // The side of the lower tier where it ends, and a thick wall beside the upper one.
    void cheek(const Run &run,size_t joint,bool begins){
        const Spot front=run.at(joint,-.35f),end=run.at(joint,rows*depth+2),along=begins?run.front[joint]-run.front[joint+1]:run.front[joint]-run.front[joint-1];
        const auto c=[&](Spot s,float y,float light){return corner(at(s,y),length(s-front)/8,(landing+3-y)/8,light);};
        quad(Concrete,{c(front,ground,.4f),c(end,ground,.4f),c(end,landing+.4f,.75f),c(front,lower+.4f,.85f)},at(front+along*4.f,lower));
    }
    void pylon(const Run &run,size_t joint,Spot along){
        const Spot side=along*(1/length(along)),from=run.at(joint,overhang-1.1f)+side*.8f,to=run.at(joint,back)+side*.8f;
        const Wall w={Concrete,8,8,.2f,ledge};
        for(float s:{0.f,-1.6f}){
            const Spot a=from+side*s,b=to+side*s,seen=a+side*(s==0?20.f:-20.f);
            wall(w,a,b,landing,30,.5f,.7f,at(seen,20));wall(w,a,b,30,roofAt(a)+.6f,.7f,.36f,at(seen,30),roofAt(b)+.6f);
        }
        const Spot a=from,b=from-side*1.6f;
        wall(w,a,b,landing,30,.62f,.88f);wall(w,a,b,30,roofAt(a)+.6f,.88f,.42f,{-10,12,0},roofAt(b)+.6f);
    }
    void tiers(const Run &run,bool (*bare)(int)){
        const size_t pieces=run.pieces();
        float way=0,wayAbove=0,start=0;                         // along the front and the upper tier, and where a picture begins behind a pillar
        for(size_t n=0;n<pieces;n++){
            const Spot a=run.front[n],b=run.front[n+1],c=run.at(n,walk),d=run.at(n+1,walk);
            wall({Panels,18,2.77f,way/18,2.63f},a,b,ground,2.63f,.6f,1);
            wall({Rail,6,1,way/6,3.58f},run.at(n,-.2f),run.at(n+1,-.2f),2.6f,3.58f,1,1,{-10,3,0});
            people(run,n,0,lower);
            // The landing behind the last row, and the wall. Behind every other pillar its picture begins anew.
            const auto floor=[&](Spot s,float v){return corner(at(s,landing),.1f,v*.5f,.3f);};
            quad(Concrete,{floor(run.at(n,rows*depth-.6f),0),floor(run.at(n+1,rows*depth-.6f),0),floor(d,1),floor(c,1)},at(a,60));
            const bool open=!bare((int)n),post=n%2==0;
            if(post)start=.125f*chance(8);
            const float along=start+(post?0:length(c-run.at(n-1,walk)))/(open?18.f:24.f);
            if(open){
                const Wall boxes={Boxes,18,12,along,landing+12};
                wall(boxes,c,d,landing,landing+1.2f,.5f,.95f);wall(boxes,c,d,landing+1.2f,ledge-2,.95f,.92f);wall(boxes,c,d,ledge-2,ledge+.2f,.92f,.5f);
                // The upper tier hangs over it, with a band of lights along its edge.
                const Spot e=run.at(n,overhang),f=run.at(n+1,overhang),g=run.at(n,back),h=run.at(n+1,back);
                const auto under=[&](Spot s,float u,float v,float light){return corner(at(s,ledge),u,v,light);};
                quad(Concrete,{under(c,0,0,.12f),under(d,1.5f,0,.12f),under(f,1.5f,.4f,.34f),under(e,0,.4f,.34f)},at(a,0));
                wall({Band,22.5f,1.7f,wayAbove/22.5f,ledge+1.7f},e,f,ledge,ledge+1.7f,1,1);
                wall({Rail,6,1,wayAbove/6,ledge+2.6f},run.at(n,overhang+.1f),run.at(n+1,overhang+.1f),ledge+1.7f,ledge+2.6f,.8f,.8f);
                people(run,n,overhang,upper);
                const Wall last={Ribs,24,24,along,31};
                wall(last,g,h,30,34,.5f,.6f);wall(last,g,h,34,roofAt(g)+.6f,.6f,.3f,{-10,12,0},roofAt(h)+.6f);
                wayAbove+=length(f-e);
            }else bareWall(c,d,landing,along);
            if(post && open && n>0 && !bare((int)n-1))pillar(run.at(n,walk-1.1f),run.out[n]*(1/length(run.out[n])),.8f,1.1f,landing,ledge,.95f);
            way+=length(b-a);
        }
        for(size_t n=0;n<=pieces;n++){
            const bool before=n>0 && !bare((int)n-1),after=n<pieces && !bare((int)n);
            if(before!=after)pylon(run,n,after?run.front[n]-run.front[n+1]:run.front[n]-run.front[n-1]);
            if(n==0 || n==pieces)cheek(run,n,n==0);
        }
    }
    // Between the long run and the right one: a bare corner with a gate and a screen.
    void cornerWall(Spot from,Spot to,bool nearSide){
        const float s=nearSide?1.f:-1.f;
        const Spot points[4]={from,{200,s*158.5f},{230,s*128.5f},to};
        for(int n=0;n<3;n++){
            wall({Panels,18,2.77f,.3f*n,ground+2.77f},points[n],points[n+1],ground,ground+2.77f,.5f,.85f);
            bareWall(points[n],points[n+1],ground+2.77f,.37f*n);
        }
        const Spot a=points[1],b=points[2],along=(b-a)*(1/length(b-a)),middle=mix(a,b,.5f);
        const Spot in=Spot{-along.z,along.x}*(dot(Spot{-along.z,along.x},middle)>0?-1.f:1.f);
        for(const Spot &p:{a,b})pillar(p+in*1.2f,in*-1.f,.9f,1.2f,ground,roofAt(p)+.6f,.8f);
        // The gate: dark inside, between two pillars and below a beam.
        const Spot gate=middle+in*.3f;
        const auto dark=[&](Spot p,float y){return corner(at(p,y),.02f,.02f,.03f);};
        quad(Concrete,{dark(gate-along*5,ground),dark(gate+along*5,ground),dark(gate+along*5,6.4f),dark(gate-along*5,6.4f)},{-10,5,0});
        for(float side:{-1.f,1.f})pillar(middle+in*1.2f+along*(side*5.7f),in*-1.f,.7f,1.2f,ground,7.6f,.9f);
        wall({Concrete,8,8,.3f,7.6f},middle+in*1.25f-along*6.4f,middle+in*1.25f+along*6.4f,6.2f,7.6f,.7f,.95f);
        // The screen, tilted towards the arena.
        const Spot low=middle+in*2.2f,high=middle+in*4.4f;const float half=14.1f,begin=nearSide?0.f:1.f;
        const auto shown=[&](Spot p,float y,float u,float v){return corner(at(p,y),u,v,1);};
        quad(Screen,{shown(low-along*half,12,begin,1),shown(low+along*half,12,1-begin,1),shown(high+along*half,28,1-begin,0),shown(high-along*half,28,begin,0)},{-10,5,0});
    }
    // Two walls of bars and the beam below them, along the vault from one place to another.
    void truss(Spot from,Spot to,float tallMiddle,float tallEnd,float half,float light){
        const float whole=length(to-from);const int parts=std::max(4,(int)(whole/20));
        const Spot along=(to-from)*(1/whole),side={-along.z,along.x};
        const auto tall=[&](float t){return tallMiddle+(tallEnd-tallMiddle)*(2*t-1)*(2*t-1);};
        float u=0;
        for(int n=0;n<parts;n++){
            const float t0=(float)n/parts,t1=(float)(n+1)/parts;
            const Spot a=mix(from,to,t0),b=mix(from,to,t1);
            const float ya=roofAt(a)-.5f,yb=roofAt(b)-.5f,next=u+whole/parts/(4*tall((t0+t1)/2));
            for(float s:{-half,half}){
                const auto g=[&](Spot p,float y,float to_,float v){return corner(at(p+side*s,y),to_,v,s<0?light:light*.6f);};
                quad(Truss,{g(a,ya-tall(t0),u,1),g(b,yb-tall(t1),next,1),g(b,yb,next,0),g(a,ya,u,0)},at(a+side*(s*40),ya),true);
            }
            const auto beam=[&](Spot p,float y,float s){return corner(at(p+side*s,y),.02f,.02f,light*.28f);};
            quad(Concrete,{beam(a,ya-tall(t0),-half-.3f),beam(b,yb-tall(t1),-half-.3f),beam(b,yb-tall(t1),half+.3f),beam(a,ya-tall(t0),half+.3f)},at(a,0));
            u=next;
        }
    }
    void floodlight(Spot place,float y,Spot facing,float half){
        const Spot along={-facing.z,facing.x};
        const auto l=[&](float s,float v){return corner(at(place+along*(s*half)-facing*(half*.25f*v),y-v*half*.68f),s*.5f+.5f,v,1);};
        quad(Flood,{l(-1,1),l(1,1),l(1,0),l(-1,0)},at(place+facing*60.f,2));
    }
    void roofs(){
        // The vault in squares of one picture. Columns and lines are mirrored here and there, and some squares have lamps.
        constexpr int columns=24,lines=16;const float tile=24;const Spot from={-304,-192};
        std::array<bool,columns> flipU;std::array<bool,lines> flipV;
        for(bool &f:flipU)f=chance(2)!=0;
        for(bool &f:flipV)f=chance(2)!=0;
        for(int k=0;k<lines;k++)for(int n=0;n<columns;n++){
            const Look look=chance(3)==0?Lamps:Ribs;
            const auto c=[&](int dx,int dz){
                const Spot p=from+Spot{tile*(float)(n+dx),tile*(float)(k+dz)};
                const float o=std::min(outward(p),1.1f),light=.80f-.50f*o*o*o*o;
                return corner(at(p,roofAt(p)),flipU[(size_t)n]?1.f-dx:(float)dx,flipV[(size_t)k]?1.f-dz:(float)dz,light);
            };
            if(outward(from+Spot{tile*(n+.5f),tile*(k+.5f)})<1.12f)quad(look,{c(0,0),c(1,0),c(1,1),c(0,1)},{-16,0,0});
        }
        // Across the arena large trusses, along it smaller ones, and floodlights below the large ones.
        const auto reach=[](float x){const float q=std::min(std::fabs(x+16)/258,.999f);return 170*std::pow(1-std::pow(q,4.5f),1/4.5f);};
        for(int n=0;n<10;n++){
            const float x=-232+48.f*n,z=reach(x)*.985f;
            truss({x,-z},{x,z},10,5,1.6f,.85f);
            for(int k=-3;k<=3;k++){
                const float deep=k*36.f+(chance(9)-4),m=deep/z;
                if(std::fabs(deep)>z-30 || chance(7)==0)continue;
                for(float side:{-1.f,1.f})floodlight({x+side*2.6f,deep},roofAt({x,deep})-.9f-(10-5*m*m),{side,0},3.6f);
            }
        }
        for(float z:{-92.f,0.f,92.f})truss({-16-258*.93f,z},{-16+258*.93f,z},5.5f,4,1,.7f);
        // The floor between the arena and the stands. The course lies on it.
        const auto f=[&](float x,float z){return corner({x,ground,z},x/8,z/8,.42f);};
        quad(Concrete,{f(-290,-190),f(260,-190),f(260,190),f(-290,190)},{-10,100,0});
    }
    // In the middle hangs a cube of screens, on four ropes.
    void cube(){
        const Spot middle={-16,0};const float half=13,low=29,high=43;
        for(const Spot &out:{Spot{1,0},Spot{0,1},Spot{-1,0},Spot{0,-1}}){
            const Spot along={-out.z,out.x};
            const auto c=[&](float s,float y,float u,float v,float tilt){return corner(at(middle+out*(half-tilt)+along*(s*(half-tilt)),y),u,v,1);};
            quad(Screen,{c(-1,low,1,1,1.4f),c(1,low,0,1,1.4f),c(1,high,0,0,0),c(-1,high,1,0,0)},at(middle+out*90.f,2));
            const Spot rope=middle+out*(half-1.5f)+along*(half-1.5f);
            const Wall r={Concrete,8,8,0,high};
            wall(r,rope-along*.18f,rope+along*.18f,high,roofAt(rope),.3f,.2f,at(middle+out*90.f,2));
            wall(r,rope-out*.18f,rope+out*.18f,high,roofAt(rope),.3f,.2f,at(middle+along*90.f,2));
        }
        const auto c=[&](float x,float z){return corner({middle.x+x*(half-1.4f),low,middle.z+z*(half-1.4f)},.1f,.1f,.10f);};
        quad(Concrete,{c(-1,-1),c(1,-1),c(1,1),c(-1,1)},{-16,0,0});
    }
    // A frame of steel behind each banner, and lamps that shine on it.
    void frames(){
        for(const Mount &m:mounts()){
            const Spot along={-m.facing.z,m.facing.x},out=m.facing*-1.f;const float w=bannerWide/2+.35f,h=bannerTall/2+.35f;
            const Wall steel={Concrete,8,8,.4f,m.height+h};
            const Spot left=m.place-along*w+out*.12f,right=m.place+along*w+out*.12f;
            wall(steel,left,right,m.height-h,m.height+h,.16f,.24f,at(m.place+m.facing*30.f,2));
            for(const Spot &s:{left,right})wall(steel,s,s+out,m.height-h,m.height+h,.1f,.2f,at(s+(s-m.place),2));
            const auto under=[&](Spot s){return corner(at(s,m.height-h),.1f,.1f,.06f);};
            quad(Concrete,{under(left),under(right),under(right+out),under(left+out)},at(m.place,0));
        }
    }
public:
    Hall build(){
        const Run around=longRun(),right=rightRun();
        tiers(around,bareLong);tiers(right,bareRight);
        cornerWall(around.at(around.pieces(),walk),right.at(0,walk),true);
        cornerWall(around.at(0,walk),right.at(right.pieces(),walk),false);
        roofs();cube();frames();
        return std::move(hall);
    }
};
inline Hall build(){return Builder().build();}
}
