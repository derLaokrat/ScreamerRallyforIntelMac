// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// The app's own instruments and messages for a race of Screamer Rally. This
// file decides what goes where, in units of a 1920 x 1080 screen, and needs
// nothing of the system, so that it can be looked at without a Mac.
namespace RaceHud {

// German on a Mac that speaks it. Set once, before anything is drawn.
inline bool german=false;
inline std::string say(const std::string &english){
    static const std::map<std::string,std::string> words={{"Position","Platz"},{"Lap","Runde"},{"This lap","Diese Runde"},{"Replay","Wiederholung"},{"Best","Beste"},
        {"Total","Gesamt"},{"Wrong way","Falsche Richtung"},{"Best lap","Beste Runde"},{"GO","LOS"},
        {"External","Strecke"},{"In-car","Cockpit"},{"Back","Hinten"},{"Bonnet","Haube"},{"Near","Nah"},{"Finish","Im Ziel"}};
    const auto it=german?words.find(english):words.end();return it==words.end()?english:it->second;
}

struct Car { double share=0; bool own=false; int player=0; };     // 1 and 2 where two play on one screen
struct Sector { double time=0,best=0; };        // 0: none yet
enum Turn { NoTurn=-1, Left, Right, HardLeft, HardRight, BothWays };
struct Values {
    int lap=1,laps=1,cars=1,place=0,gear=0;     // place 0: nobody to race against
    double lapTime=0,totalTime=0,bestLap=0,bestTotal=0;
    double speed=0,engine=0;                    // km/h, share of the engine's limit
    std::vector<Car> course;
    std::vector<Sector> sectors;                // only against the clock
    int countdown=-1,turn=NoTurn;               // 3, 2, 1 and 0 for the start
    bool gapShown=false,newBestLap=false,wrongWay=false,mirror=false;
    double gap=0;                               // seconds behind, negative ahead
    float leaderSeen=0;                         // how well the first car can be seen, 0 to 1, and where it is, in pixels
    float leaderX=0,leaderY=0;
    std::string camera;                         // its name, in a replay
    bool instruments=true;                      // not from beside the course
    double laurel=0;                            // how much of the wreath around a first place has grown
    // Where two share the screen, each half says whose it is.
    int player=0;                               // 1 or 2
    std::string name;
    int finished=0;                             // the place, once this player has arrived
};

struct Color { float r,g,b,a; };
constexpr Color white(float a=1){return {1,1,1,a};}
constexpr Color ink(float a=1){return {14/255.f,17/255.f,22/255.f,a};}
constexpr Color hot(float a=1){return {1,74/255.f,36/255.f,a};}
constexpr Color good(float a=1){return {120/255.f,220/255.f,140/255.f,a};}
// The original's arrows: blue for a bend, red for a hard one, yellow for a fork.
constexpr Color bend(){return {92/255.f,150/255.f,1,1};}
constexpr Color hardBend(){return {1,80/255.f,49/255.f,1};}
constexpr Color fork(){return {1,200/255.f,72/255.f,1};}
// Two on one screen: orange and blue, for each of them in both halves.
constexpr Color playerColor(int player){return player==2?bend():hot();}

// Matches the structure of the same name in World.metal.
struct Quad {
    float rect[4];      // left, top, width, height in pixels
    float source[4];    // its part of the glyph sheet, or the numbers of the shape
    float color[4];
    float kind[4];      // which shape, then its remaining numbers
};
enum Shape { Glyph=0, GlyphShade=1, Box=2, Arc=3, Line=4, Leaf=5 };

// ---- the glyph sheet -------------------------------------------------------
enum Style { Label, Place, Count, LapTime, Row, Value, Speed, Gear, Marker, Tag, Message, Gap, Start, StyleCount };
struct Face { float size; int weight; float track; bool even,shaded; };    // even: all digits are equally wide
inline const Face &face(int style){
    static const Face faces[StyleCount]={{17,600,0,true,true},{62,800,-.03f,false,true},{28,600,0,true,true},{50,800,-.03f,true,true},
        {18,600,0,true,true},{21,700,-.01f,true,true},{82,800,-.035f,true,true},{33,800,0,true,false},{15.5f,800,0,true,false},{21,800,0,true,false},
        {32,800,-.01f,true,false},{29,800,-.01f,true,false},{210,800,-.03f,true,true}};
    return faces[style];
}
// Everything the instruments ever write, so that the sheet is drawn once.
inline const std::vector<std::string> &tokens(int style){
    static const auto digits=[](std::vector<std::string> more){for(char c='0';c<='9';c++)more.push_back(std::string(1,c));return more;};
    static const auto letters=[](std::vector<std::string> more){for(char c='A';c<='Z';c++)more.push_back(std::string(1,c));return more;};
    static const std::vector<std::string> all[StyleCount]={{say("Position"),say("Lap"),say("This lap"),say("Replay"),say("Finish")},digits({say("Position")}),
        digits(letters({"/","-","."," ",say("External"),say("In-car"),say("Back"),say("Bonnet"),say("Near")})),digits({":","."}),
        {say("Best"),say("Total"),"km/h","A","B","C","D","E"},digits({":",".","–"}),digits({}),digits({"R","N"}),digits({}),{"1"},
        digits({say("Wrong way"),say("Best lap"),":","."}),digits({":",".","+","−"}),{"1","2","3",say("GO")}};
    return all[style];
}

// A set of faces with everything that is ever written in them.
struct Fonts {
    const Face *faces;const std::vector<std::string> *tokens;int count;
    const Face &operator[](int style)const{return faces[style];}
};
inline const Fonts &fonts(){static const Fonts set={&face(0),&tokens(0),StyleCount};return set;}

// One token as the system draws it: pixels around the pen on the baseline.
struct Stamp {
    int left=0,top=0,width=0,height=0;
    float advance=0;                    // in pixels
    std::vector<uint8_t> coverage;
    float added=0;                      // how much room it got to be as wide as the other digits
};
struct GlyphPlace { int x=0,y=0,width=0,height=0,left=0,top=0; float advance=0,added=0; };
struct Sheet {
    int width=2048,height=0;
    float scale=0;                      // pixels per unit it was drawn for
    const Fonts *fonts=nullptr;
    std::vector<uint8_t> pixels;        // two bytes each: coverage and its soft shade
    std::map<std::pair<int,std::string>,GlyphPlace> glyphs;
    // How the font moves two parts of a text that stand side by side, as a share of the size. Asked once for each pair.
    std::function<float(const Face&,const std::string&,const std::string&)> kerning;
    mutable std::map<std::tuple<int,std::string,std::string>,float> pairs;
    float kern(int style,const std::string &a,const std::string &b)const{
        if(!kerning)return 0;
        const auto [it,fresh]=pairs.try_emplace({style,a,b},0.f);
        if(fresh)it->second=kerning((*fonts)[style],a,b);
        return it->second;
    }
    const GlyphPlace *find(int style,const std::string &token)const{auto it=glyphs.find({style,token});return it==glyphs.end()?nullptr:&it->second;}
};

// Three running means come close to a gaussian and take the same time for any width.
inline void soften(std::vector<uint8_t> &a,int w,int h,float sigma){
    const int r=std::max(1,(int)std::lround((std::sqrt(4*sigma*sigma+1)-1)/2));
    std::vector<uint8_t> b(a.size());
    auto pass=[&](const uint8_t *in,uint8_t *out,int n,int step){
        int sum=0;const int size=2*r+1;
        for(int i=0;i<std::min(r,n);i++)sum+=in[i*step];
        for(int i=0;i<n;i++){
            if(i+r<n)sum+=in[(i+r)*step];
            out[i*step]=(uint8_t)((sum+r)/size);
            if(i-r>=0)sum-=in[(i-r)*step];
        }
    };
    for(int k=0;k<3;k++){
        for(int y=0;y<h;y++)pass(&a[(size_t)y*w],&b[(size_t)y*w],w,1);
        for(int x=0;x<w;x++)pass(&b[x],&a[x],h,w);
    }
}

inline bool isDigit(const std::string &token){return token.size()==1 && token[0]>='0' && token[0]<='9';}
// Digits that take turns need the same room. Where a font has none like that, the
// widest one says how much: its ink and a little air, so the others do not drift apart.
inline void level(const Face &face,const std::vector<std::string> &tokens,std::vector<Stamp> &stamps,float scale){
    float widest=0,narrowest=1e9f,ink=0;
    for(size_t n=0;n<stamps.size();n++)if(isDigit(tokens[n])){
        widest=std::max(widest,stamps[n].advance);narrowest=std::min(narrowest,stamps[n].advance);
        ink=std::max(ink,(float)stamps[n].width-2);        // a stamp has a pixel of air on both sides
    }
    if(widest-narrowest<.02f*face.size*scale)return;
    const float room=std::min(widest,ink+(std::max(.035f*face.size,1.6f)-face.track*face.size)*scale);
    for(size_t n=0;n<stamps.size();n++)if(isDigit(tokens[n]) || tokens[n]=="–"){      // a dash stands for a digit that is not known yet
        Stamp &s=stamps[n];
        s.added=room-s.advance;s.advance=room;
        s.left+=(int)std::lround(s.added*.5f);
    }
}

// Draw is a function (face, token, scale) -> Stamp.
template<class Draw> Sheet buildSheet(const Fonts &fonts,float scale,Draw draw){
    // A wider sheet for the letters of a large screen, because no side of a texture may exceed 16384.
    Sheet sheet;sheet.scale=scale;sheet.fonts=&fonts;if(scale>1.5f)sheet.width=4096;
    constexpr float sigma=5;
    int x=0,y=0,row=0;
    const auto place=[&](int style,const std::string &token,const Stamp &s){
        const bool shaded=fonts[style].shaded;
        const int pad=shaded?(int)std::ceil(3*sigma*scale):1,w=s.width+2*pad,h=s.height+2*pad;
        if(w>sheet.width)return;
        if(x+w>sheet.width){x=0;y+=row;row=0;}
        row=std::max(row,h);
        if(y+row>sheet.height){sheet.height=y+row;sheet.pixels.resize((size_t)sheet.width*sheet.height*2);}
        std::vector<uint8_t> shade((size_t)w*h);
        for(int j=0;j<s.height;j++)for(int i=0;i<s.width;i++)shade[(size_t)(j+pad)*w+i+pad]=s.coverage[(size_t)j*s.width+i];
        for(int j=0;j<h;j++)for(int i=0;i<w;i++)sheet.pixels[((size_t)(y+j)*sheet.width+x+i)*2]=shade[(size_t)j*w+i];
        if(shaded){
            soften(shade,w,h,sigma*scale);
            for(int j=0;j<h;j++)for(int i=0;i<w;i++)sheet.pixels[((size_t)(y+j)*sheet.width+x+i)*2+1]=shade[(size_t)j*w+i];
        }
        sheet.glyphs[{style,token}]={x,y,w,h,s.left-pad,s.top-pad,s.advance,s.added};
        x+=w;
    };
    for(int style=0;style<fonts.count;style++){
        const auto &tokens=fonts.tokens[style];
        std::vector<Stamp> stamps;
        for(const auto &token:tokens)stamps.push_back(draw(fonts[style],token,scale));
        if(fonts[style].even)level(fonts[style],tokens,stamps,scale);
        for(size_t n=0;n<tokens.size();n++)place(style,tokens[n],stamps[n]);
    }
    return sheet;
}

inline std::string clock(double seconds){
    if(!(seconds>0) || seconds>=360000)return "–:––.––";
    const long long c=(long long)std::floor(seconds*100+1e-6),minutes=c/6000;char text[32];
    if(minutes<60)snprintf(text,sizeof text,"%lld:%02lld.%02lld",minutes,c/100%60,c%100);
    else snprintf(text,sizeof text,"%lld:%02lld:%02lld",minutes/60,minutes%60,c/100%60);
    return text;
}

class Painter {
public:
    // A view may begin below the top of the screen, and have a size of its own.
    Painter(const Sheet &sheet,float width,float height,float from=0,float size=0):sheet(sheet),w(width),h(height),y0(from),
        k(size>0?size:std::min(width/1920,height/1080)){}
    // Distances from the edge that a thing belongs to; the middle counts from the centre.
    float left(float x)const{return x*k;}
    float right(float x)const{return w-x*k;}
    float middle(float x)const{return w*.5f+x*k;}
    float bottom(float y)const{return y0+h-y*k;}
    float top(float y)const{return y0+y*k;}
    float scale()const{return k;}
    // Width of a text in units.
    float length(const std::string &text,int style)const{return set(text,style).width;}
    void box(float x,float y,float width,float height,float radius,Color c,float border=0){
        const float x0=std::round(x),y0=std::round(y),x1=std::round(x+width),y1=std::round(y+height);
        shapes.push_back({{x0-1,y0-1,x1-x0+2,y1-y0+2},{(x1-x0)*.5f,(y1-y0)*.5f,radius*k,border*k},{c.r,c.g,c.b,c.a},{Box,0,0,0}});
    }
    // Angles run clockwise from the right, like on the screen.
    void arc(float x,float y,float radius,float thick,float from,float sweep,Color c){
        const float reach=(radius+thick*.5f)*k+1;
        shapes.push_back({{x-reach,y-reach,2*reach,2*reach},{radius*k,thick*.5f*k,from,std::max(sweep,.0001f)},{c.r,c.g,c.b,c.a},{Arc,0,0,0}});
    }
    void line(float x0,float y0,float x1,float y1,float thick,Color c,bool round=true){
        const float pad=thick*.5f*k+1,l=std::min(x0,x1)-pad,t=std::min(y0,y1)-pad;
        shapes.push_back({{l,t,std::fabs(x1-x0)+2*pad,std::fabs(y1-y0)+2*pad},{x0-l,y0-t,x1-l,y1-t},{c.r,c.g,c.b,c.a},{Line,thick*.5f*k,round?1.f:0.f,0}});
    }
    void disc(float x,float y,float radius,Color c){line(x,y,x,y,2*radius,c);}
    // From tip to tip. Wide: across its middle.
    void leaf(float x0,float y0,float x1,float y1,float wide,Color c){
        line(x0,y0,x1,y1,wide,c);shapes.back().kind[0]=Leaf;
    }
    // y is the baseline. align: 0 starts at x, .5 is centred on it, 1 ends there. Returns the width in units.
    float text(float x,float y,const std::string &s,int style,Color c,float align=0){
        const Typeset line=set(s,style);
        const float size=line.width,base=std::round(y),start=x-align*size*k;
        const float fit=sheet.scale>0?k/sheet.scale:1;      // 1 except while the window changes its size
        for(const auto &[part,at]:line.parts){
            if(const auto *g=sheet.find(style,part)){
                Quad q={{std::round(start+at*k)+g->left*fit,base+g->top*fit,g->width*fit,g->height*fit},
                    {(float)g->x/sheet.width,(float)g->y/sheet.height,(float)g->width/sheet.width,(float)g->height/sheet.height},{c.r,c.g,c.b,c.a},{Glyph,0,0,0}};
                glyphs.push_back(q);
                if((*sheet.fonts)[style].shaded){const Color d=ink(.55f*c.a);q.color[0]=d.r;q.color[1]=d.g;q.color[2]=d.b;q.color[3]=d.a;q.kind[0]=GlyphShade;shades.push_back(q);}
            }
        }
        return size;
    }
    std::vector<Quad> finish()const{
        std::vector<Quad> all=shapes;all.insert(all.end(),shades.begin(),shades.end());all.insert(all.end(),glyphs.begin(),glyphs.end());return all;
    }
private:
    // The parts of a text, where each begins, and how wide all of it is, in units.
    struct Typeset { std::vector<std::pair<std::string,float>> parts;float width=0; };
    Typeset set(const std::string &text,int style)const{
        Typeset line;
        if(!sheet.fonts || sheet.scale<=0)return line;
        const Face &face=(*sheet.fonts)[style];
        const auto parts=split(style,text);
        float pen=0;
        for(size_t n=0;n<parts.size();n++){
            const auto *g=sheet.find(style,parts[n]);
            const float advance=g?g->advance/sheet.scale:0,added=g?g->added/sheet.scale:0;
            // Nothing pushes the first digit about, so it only takes its own room.
            const bool first=n==0 && added!=0;
            if(n>0){
                pen+=face.track*face.size;
                if(!isDigit(parts[n-1]) && !isDigit(parts[n]))pen+=sheet.kern(style,parts[n-1],parts[n])*face.size;
            }
            line.parts.push_back({parts[n],first?pen-.5f*added:pen});
            pen+=first?advance-added:advance;
        }
        line.width=pen;
        return line;
    }
    // Whole words where the sheet has them, single characters otherwise.
    std::vector<std::string> split(int style,const std::string &text)const{
        if(sheet.find(style,text))return {text};
        std::vector<std::string> parts;
        for(size_t n=0;n<text.size();){size_t end=n+1;while(end<text.size() && (text[end]&0xc0)==0x80)end++;parts.push_back(text.substr(n,end-n));n=end;}
        return parts;
    }
    const Sheet &sheet;float w,h,y0,k;
    std::vector<Quad> shapes,shades,glyphs;
};

constexpr float pi=3.14159265f, boxTone=.30f, dialTone=.36f;

// The original hangs a wreath around a first place. So does the app, in its own
// words: leaves in pairs that grow from the bow upwards, for a share from 0 to 1.
// Plain: all in white, on a coloured ground.
constexpr Color laurelLeaf(float a=1){return {126/255.f,205/255.f,112/255.f,a};}
constexpr Color laurelShade(float a=1){return {82/255.f,160/255.f,84/255.f,a};}
inline void laurel(Painter &p,float x,float y,float radius,float grown,bool plain=false){
    if(grown<=0)return;
    const float R=radius*p.scale();constexpr int pairs=7;
    auto eased=[](float t){t=std::clamp(t,0.f,1.f);return 1-(1-t)*(1-t)*(1-t);};
    for(float side:{-1.f,1.f})for(int n=0;n<pairs;n++){
        const float ready=eased((std::min(grown,1.f)*(pairs+2)-n)/3);
        if(ready<=0)continue;
        const float share=(float)n/(pairs-1),turn=(20+104*share)*pi/180,length=R*(.50f-.12f*share)*ready;
        const float px=x+side*R*std::sin(turn),py=y+R*std::cos(turn);
        // Upwards along the wreath, one leaf leaning out and one in.
        auto leaf=[&](float lean,float size,Color c){
            const float a=turn+lean,dx=side*std::cos(a),dy=-std::sin(a);
            p.leaf(px-dx*.12f*length,py-dy*.12f*length,px+dx*size*length,py+dy*size*length,.40f*length*size/p.scale(),c);
        };
        leaf(.62f,.86f,plain?white(.72f):laurelShade());leaf(-.50f,1,plain?white():laurelLeaf());
    }
    // The bow holds both ends together.
    const float tie=eased(grown*4),by=y+R*1.02f;const Color red=plain?white():hot();
    for(float side:{-1.f,1.f}){
        p.line(x,by,x+side*.30f*R*tie,by+.22f*R*tie,.11f*radius,red);
        p.leaf(x,by,x+side*.60f*R*tie,by-.10f*R*tie,.34f*radius*tie,red);
    }
    p.disc(x,by,.10f*radius*tie,plain?white():Color{1,132/255.f,96/255.f,1});
}

// A turn arrow in the middle of a card of 104 units.
inline void arrow(Painter &p,float x,float y,int turn){
    const float k=p.scale(),thick=11;const Color c=turn==BothWays?fork():turn==HardLeft||turn==HardRight?hardBend():bend();
    auto line=[&](float side,float x0,float y0,float x1,float y1){p.line(x+side*x0*k,y+y0*k,x+side*x1*k,y+y1*k,thick,c);};
    // Drawn for a turn to the left. The other side is its reflection.
    auto curve=[&](float side,float stem){
        line(side,stem,32,stem,0);
        p.arc(x+side*(stem-20)*k,y,20,thick,side>0?-.5f*pi:pi,.5f*pi,c);
        line(side,stem-20,-20,-28,-20);line(side,-30,-20,-14,-36);line(side,-30,-20,-14,-4);
    };
    if(turn==Left||turn==Right)curve(turn==Left?1:-1,18);
    else if(turn==BothWays){curve(1,0);curve(-1,0);}
    else {
        const float side=turn==HardLeft?1:-1;
        line(side,24,32,24,-10);p.arc(x+side*3*k,y-10*k,21,thick,pi,pi,c);
        line(side,-18,-10,-18,24);line(side,-18,26,-34,10);line(side,-18,26,-2,10);
    }
}

// Two views, one above the other, have the same instruments a little smaller.
constexpr float halfSize=.84f;
inline float unitsFor(float width,float height,bool half){return std::min(width/1920,height/1080)*(half?halfSize:1);}

// One of two has arrived, while the other may still be driving.
inline void finish(Painter &p,const Values &v,float height){
    const float k=p.scale(),middle=height/k*.5f;      // from the bottom, in units
    const bool won=v.finished==1;
    const std::string place=std::to_string(v.finished),time=clock(v.totalTime);
    const float word=p.length(say("Position"),Place)+16,line=word+p.length(place,Place),inside=std::max(won?0:line,p.length(time,LapTime)),up=won?46:0;
    p.box(p.middle(-.5f*inside-52),p.bottom(middle+112+up),(inside+104)*k,(224+2*up)*k,28,ink(.55f));
    p.text(p.middle(0),p.bottom(middle+70+up),say("Finish"),Label,white(.92f),.5f);
    if(won){
        laurel(p,p.middle(0),p.bottom(middle+34),62,(float)v.laurel);
        p.text(p.middle(0),p.bottom(middle+12),place,Place,white(),.5f);
    }else{
        p.text(p.middle(-.5f*line),p.bottom(middle-2),say("Position"),Place,white());
        p.text(p.middle(-.5f*line+word),p.bottom(middle-2),place,Place,white());
    }
    p.text(p.middle(0),p.bottom(middle-74-up),time,LapTime,white(.92f),.5f);
}

// Height is that of the view, which begins at from. Size: pixels per unit.
inline std::vector<Quad> paint(const Values &v,const Sheet &sheet,float width,float height,float from=0,float size=0){
    Painter p(sheet,width,height,from,size);
    const float k=p.scale();
    const bool ranked=v.place>0,against=!v.sectors.empty();
    const Color accent=playerColor(v.player);

    if(v.player==2)p.box(0,from-3*k,width,6*k,0,ink(.94f));     // between the two halves

    // ---- whose half this is, at the bottom left
    const float named=v.name.empty()?0:p.length(v.name,Count)+76+14;
    if(!v.name.empty()){
        p.box(p.left(48),p.bottom(112),(named-14)*k,64*k,24,ink(boxTone));
        p.disc(p.left(78),p.bottom(80),9,accent);
        p.text(p.left(100),p.bottom(70),v.name,Count,white());
    }
    if(v.finished){finish(p,v,height);return p.finish();}

    // ---- which camera shows a replay, at the bottom left
    if(!v.camera.empty()){
        const std::string camera=say(v.camera);
        const float inside=std::max(p.length(say("Replay"),Label),p.length(camera,Count));
        p.box(p.left(48),p.bottom(144),(inside+48)*k,96*k,24,ink(boxTone));
        p.text(p.left(72),p.bottom(110),say("Replay"),Label,white(.92f));
        p.text(p.left(72),p.bottom(72),camera,Count,white());
    }
    if(!v.instruments)return p.finish();

    // ---- place and lap, at the left
    if(ranked||!against){
        const float digit=p.length("0",Place);
        auto of=[&](int n){return "/"+std::to_string(n);};
        const float wreath=ranked?50*(float)std::clamp(v.laurel,0.,1.):0;     // makes room for its leaves
        const float first=ranked?48+std::max(p.length(say("Position"),Label),wreath+digit+5+p.length(of(v.cars),Count)):0;
        const float second=against?0:24+std::max(p.length(say("Lap"),Label),digit*std::to_string(v.laps).size()+5+p.length(of(v.laps),Count))+26;
        p.box(p.left(48),p.top(44),(first+second)*k,116*k,24,ink(boxTone));
        auto fraction=[&](float x,const char *label,int n,int all,float room){
            p.text(p.left(x),p.top(78),say(label),Label,white(.92f));
            const float used=p.text(p.left(x-2+.5f*room),p.top(138),std::to_string(n),Place,white());
            p.text(p.left(x+used+room+3),p.top(138),of(all),Count,white(.92f));
        };
        if(ranked){
            laurel(p,p.left(70+.5f*wreath+.5f*p.length(std::to_string(v.place),Place)),p.top(115.5f),34,wreath>0?(float)v.laurel:0);
            fraction(72,"Position",v.place,v.cars,wreath);
        }
        if(ranked && !against)p.line(p.left(48+first),p.top(66),p.left(48+first),p.top(138),1.5f,white(.14f),false);
        if(!against)fraction(48+first+24,"Lap",v.lap,v.laps,0);
    }

    // ---- times, at the right
    const std::string now=clock(std::max(v.lapTime,.0001)),total=clock(std::max(v.totalTime,.0001));
    const float names=std::max(p.length(say("Best"),Row),p.length(say("Total"),Row))+15;
    const float large=48+p.length(now,LapTime),small=std::max(p.length(total,Value),p.length("00:00.00",Value)),edge=48+large+24+names+small+24;
    p.box(p.right(edge),p.top(44),(edge-48)*k,116*k,24,ink(boxTone));
    p.text(p.right(edge-24),p.top(78),say("This lap"),Label,white(.92f));
    p.text(p.right(edge-24),p.top(136),now,LapTime,white());
    p.line(p.right(edge-large),p.top(66),p.right(edge-large),p.top(138),1.5f,white(.14f),false);
    auto row=[&](float y,const char *label,const std::string &value){
        p.text(p.right(edge-large-24),p.top(y),say(label),Row,white(.92f));p.text(p.right(72),p.top(y),value,RaceHud::Value,white(),1);
    };
    row(against?113:95,"Best",clock(v.bestLap));
    if(!against)row(131,"Total",total);
    if(against){
        p.box(p.right(edge),p.top(174),(edge-48)*k,(v.sectors.size()*32+30)*k,24,ink(boxTone));
        for(size_t n=0;n<v.sectors.size();n++){
            const auto &s=v.sectors[n];const float y=p.top(213+32*(float)n);
            p.text(p.right(edge-24),y,std::string(1,(char)('A'+n)),Row,white(.92f));
            p.text(p.right(72+small+40),y,clock(s.time),RaceHud::Value,s.time>0 && s.best>0 && s.time<=s.best?good():white(),1);
            p.text(p.right(72),y,clock(s.best),RaceHud::Value,white(.7f),1);
        }
    }

    // ---- where everybody is on this lap, at the top. Two who share the screen
    // need all of the road: there it stands at the bottom, beside the name, and
    // the distance to the other one follows it.
    const double behind=std::fabs(v.gap);
    char seconds[16];snprintf(seconds,sizeof seconds,"%.2f",behind);
    const std::string sign=v.gap<0?"−":"+",gap=behind<59.995?seconds:clock(behind);
    const Color gapColor=v.gap<0?good():hot();
    float after=48+named;
    if(!v.course.empty()){
        const float span=v.player?340:500,y=v.player?p.bottom(80):p.top(v.mirror?38:72),x0=v.player?p.left(after+26):p.middle(-.5f*span),tall=v.player?64:40;
        p.box(x0-26*k,y-.5f*tall*k,(span+52)*k,tall*k,v.player?24:20,ink(boxTone));
        p.line(x0,y,x0+span*k,y,4,white(.30f));
        after+=span+52+14;
        auto at=[&](const Car &c){return x0+span*k*(float)std::clamp(c.share,0.,1.);};
        for(const auto &c:v.course)if(c.own)p.line(x0,y,at(c),y,4,accent);
        for(const auto &c:v.course)if(!c.own && !c.player)p.disc(at(c),y,6,white());
        for(const auto &c:v.course)if(!c.own && c.player){p.disc(at(c),y,11,ink(.9f));p.disc(at(c),y,9,playerColor(c.player));}
        for(const auto &c:v.course)if(c.own){
            p.disc(at(c),y,14,ink(.9f));p.disc(at(c),y,12,accent);
            if(ranked)p.text(at(c),y+5.6f*k,std::to_string(v.place),Marker,white(),.5f);
        }
    }
    if(v.player && v.gapShown){
        const float first=p.length(sign,Gap)+3;
        p.box(p.left(after),p.bottom(112),(first+p.length(gap,Gap)+48)*k,64*k,24,ink(boxTone));
        p.text(p.left(after+24),p.bottom(80)+.36f*face(Gap).size*k,sign,Gap,gapColor);p.text(p.left(after+24+first),p.bottom(80)+.36f*face(Gap).size*k,gap,Gap,white());
    }
    // The picture of the mirror has square corners. The frame covers them.
    // It lies where the original has it: 320 x 84 of 640 x 480 points, at 161, 34.
    const float mirrorTop=34*2.25f,mirrorHeight=84*2.25f,mirrorWidth=320*2.25f;
    if(v.mirror)p.box(p.middle((161-320)*2.25f-4),p.top(mirrorTop-4),(mirrorWidth+8)*k,(mirrorHeight+8)*k,12,ink(.92f),6);

    // ---- messages, one below the other
    float y=v.mirror?mirrorTop+mirrorHeight+22:v.player?44:116;
    auto pill=[&](const std::string &a,const std::string &b,int style,Color ca,Color cb,Color back){
        const float gap=b.empty()?0:style==Gap?3:14,la=p.length(a,style),lb=p.length(b,style),inside=la+gap+lb,tall=56;
        p.box(p.middle(-.5f*inside-30),p.top(y),(inside+60)*k,tall*k,28,back);
        const float base=p.top(y+.5f*tall+.36f*face(style).size);
        p.text(p.middle(-.5f*inside),base,a,style,ca);
        if(!b.empty())p.text(p.middle(-.5f*inside+la+gap),base,b,style,cb);
        y+=tall+14;
    };
    if(v.wrongWay)pill(say("Wrong way"),"",Message,white(),white(),hot());
    if(v.newBestLap)pill(say("Best lap"),v.bestLap>0?clock(v.bestLap):"",Message,ink(),ink(),white());
    if(v.gapShown && !v.player)pill(sign,gap,Gap,gapColor,white(),ink(.55f));
    if(v.turn!=NoTurn){p.box(p.middle(-56),p.top(y),112*k,112*k,28,ink(.70f));arrow(p,p.middle(0),p.top(y+56),v.turn);y+=126;}
    if(v.countdown>=0 && v.countdown<=3)
        p.text(p.middle(0),v.player?p.bottom(height/k*.5f-75):p.top(v.mirror?520:430),v.countdown?std::to_string(v.countdown):say("GO"),Start,v.countdown?white():hot(),.5f);
    if(v.leaderSeen>0){
        // The other of two players, in the color of that one.
        const float x=v.leaderX,ground=v.leaderY-4*k,seen=std::min(v.leaderSeen,1.f);
        auto faded=[&](Color c){c.a*=seen;return c;};
        p.line(x,ground,x,ground-24*k,3,faded(white(.9f)));
        if(v.player){p.disc(x,ground-34*k,13,faded(ink(.9f)));p.disc(x,ground-34*k,11,faded(playerColor(3-v.player)));}
        else {p.disc(x,ground-38*k,17,faded(hot()));p.text(x,ground-30.4f*k,"1",Tag,faded(white()),.5f);}
    }

    // ---- engine, speed and gear, at the bottom right
    constexpr float redline=.80f;
    const float cx=p.right(194),cy=p.bottom(194),start=.75f*pi,sweep=1.5f*pi,engine=(float)std::clamp(v.engine,0.,1.);
    p.disc(cx,cy,134,ink(dialTone));
    p.arc(cx,cy,117,11,start,redline*sweep-.05f,white(.20f));
    p.arc(cx,cy,117,11,start+redline*sweep+.05f,(1-redline)*sweep-.05f,hot(.55f));
    p.arc(cx,cy,117,11,start,engine*sweep,engine>=redline?hot():white());
    for(int n=0;n<=10;n++){
        const float a=start+sweep*n/10,c=std::cos(a),s=std::sin(a),inner=(103-(n%2?5:8))*k,outer=103*k;
        p.line(cx+c*inner,cy+s*inner,cx+c*outer,cy+s*outer,2,n>=8?hot(.9f):white(.5f),false);
    }
    p.box(cx-25*k,cy+70*k,50*k,50*k,15,white());
    p.text(cx,cy+18*k,std::to_string((int)std::lround(std::clamp(v.speed,0.,999.))),Speed,white(),.5f);
    p.text(cx,cy+45*k,"km/h",Row,white(.92f),.5f);
    p.text(cx,cy+107*k,v.gear<0?"R":v.gear==0?"N":std::to_string(std::min(v.gear,9)),Gear,ink(),.5f);
    return p.finish();
}

} // namespace RaceHud
