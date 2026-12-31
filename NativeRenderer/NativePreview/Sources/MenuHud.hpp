// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "RaceHud.hpp"
#include <array>
#include <optional>

// The menus of Screamer Rally in the look of the race instruments, over the
// whole screen. The game says which texts there are and what is chosen. This
// file decides what goes where, again in units of a 1920 x 1080 screen and
// without anything of the system.
namespace MenuHud {
using RaceHud::Color;using RaceHud::Painter;using RaceHud::white;using RaceHud::ink;using RaceHud::hot;

struct Row { std::string text,value; bool locked=false; int way=-1; double level=-1; };     // way: it leads to other rows, there is an arrow beside it. level: 0 to 1, or none
struct Fact { std::string label,value,note; int stars=0; double level=-1; };    // level: 0 to 1, or none
struct Card { std::string icon,text,note; };
struct Hint { std::vector<std::string> keys; std::string text; };
struct Dialog { std::string text; std::vector<std::string> options; int selected=0; };
struct Grid { int cursor=0,typed=0; std::array<std::string,3> letters; };
struct Table { std::vector<std::array<std::string,5>> rows; int selected=-1;      // number, name, car, time, points
    std::vector<int> players; };        // where two play: 1 and 2 for their rows, 0 for the others
struct Values {
    std::string screen,title,over;
    std::vector<Card> cards;
    std::vector<Row> rows;              // one of them is selected
    std::vector<Row> choices;           // side by side
    std::vector<Fact> facts,tiles;      // to read, and to change
    std::vector<Hint> hints;
    int selected=-1,choice=-1,tile=-1;
    bool across=false,editing=false;    // rows side by side; the chosen tile is being changed
    bool upper=false;                   // choices above such rows: the keys move them, not the rows
    std::optional<Grid> grid;
    std::optional<Table> table;
    std::optional<Dialog> dialog;
    bool course=false;                  // a window with a flight over the course, and its map
    std::vector<std::array<float,2>> map;       // the way around it, in a square from 0 to 1
    double along=-1;                    // where on this way the flight is, from 0 to 1
    int stage=-1;                       // the car on show
    int track=2,light=1;                // the painting behind it all, and the course in the window: by day, by night, in fog or in the rain
    double time=0;                      // seconds, for what moves by itself
    double at=-1;                       // where the marker of the list is on its way to the selected row
    double laurel=0;                    // how much of the wreath around a first place has grown
};

// Where the window with the course goes, in pixels. The app draws it before the rest.
struct Frame { float x=0,y=0,width=0,height=0,radius=0; bool shown=false; };
// What the mouse can reach, in pixels: one of the items to choose from, or a key.
struct Target { float x=0,y=0,width=0,height=0; int item=-1; std::string key; };
struct Page { std::vector<RaceHud::Quad> quads; Frame window; std::vector<Target> targets; };

// The names of courses that only the library of this player has. They have to be here before the first page.
inline std::vector<std::string> names;

enum Style { Title, Over, Big, RowText, RowValue, Name, Label, Data, Note, Key, HintText, CardText, Mode, Letter, Typed, StyleCount };
inline const RaceHud::Fonts &fonts(){
    static const RaceHud::Face faces[StyleCount]={{76,800,-.03f,false,true},{23,600,0,false,true},{150,800,-.035f,false,true},
        {31,700,-.01f,false,false},{27,600,0,true,false},{30,800,-.01f,false,false},{19,600,0,false,false},{26,700,-.01f,true,false},
        {19,600,0,true,false},{16,800,0,false,false},{21,600,0,false,true},{29,800,-.015f,false,false},{30,600,0,false,true},
        {42,800,0,false,false},{140,800,0,false,true}};
    static const auto letters=[](std::vector<std::string> words){
        for(char c=' ';c<='~';c++)words.push_back(std::string(1,c));
        for(const char *more:{"–","−","…","’"})words.push_back(more);
        if(RaceHud::german)for(const char *more:{"ä","ö","ü","Ä","Ö","Ü","ß"})words.push_back(more);
        return words;
    };
    static const auto capitals=[]{std::vector<std::string> all;for(char c='A';c<='Z';c++)all.push_back(std::string(1,c));all.push_back("–");return all;};
    // Whole words look better than single letters, so the large ones are known by name.
    static const auto either=[](const std::vector<std::string> &english,const std::vector<std::string> &german,std::vector<std::string> same){
        const auto &own=RaceHud::german?german:english;same.insert(same.end(),own.begin(),own.end());return same;
    };
    static const auto large=[]{std::vector<std::string> all={"China","Arizona","Wales"};all.insert(all.end(),names.begin(),names.end());return all;};
    static const std::vector<std::string> tokens[StyleCount]={
        letters(either({"Main menu","Your name","Track","Car","Transmission","Settings","High scores","Laps","Laps and weather","Championship","Congratulations","Better luck next time","Standings",
                        "Setup","Multiplayer","Result","Canada","Italy","Sweden","Stadium"},
                       {"Hauptmenü","Dein Name","Strecke","Auto","Getriebe","Einstellungen","Bestzeiten","Runden","Runden und Wetter","Meisterschaft","Glückwunsch","Nächstes Mal mehr Glück","Zwischenstand",
                        "Abstimmung","Zu mehreren","Ergebnis","Kanada","Italien","Schweden","Stadion"},
                       {"Pause","China","Arizona","Wales","Motrail","Skendell","Kino","Sonell","Shield"})),
        letters({}),either({"Canada","Italy","Sweden","Stadium","1","2nd","3rd","4th","5th","6th"},
                           {"Kanada","Italien","Schweden","Stadion","1","Platz 2","Platz 3","Platz 4","Platz 5","Platz 6"},large()),
        letters({}),letters({}),letters({}),letters({}),letters({}),letters({}),letters({}),letters({}),letters({}),letters({}),capitals(),capitals()};
    static const RaceHud::Fonts set={faces,tokens,StyleCount};
    return set;
}

constexpr float margin=96,tone=.46f,pi=RaceHud::pi;

// Tools shared by the pages. Positions here are units from the left and the top.
class Sketch {
public:
    Sketch(const RaceHud::Sheet &sheet,float width,float height):p(sheet,width,height),k(p.scale()),w(width/k),h(height/k){}
    Painter p;const float k,w,h;            // pixels per unit, and the screen in units
    std::vector<Target> targets;
    void reach(float x,float y,float width,float height,int item,const std::string &key=""){targets.push_back({x*k,y*k,width*k,height*k,item,key});}
    void box(float x,float y,float width,float height,float radius,Color c,float border=0){p.box(x*k,y*k,width*k,height*k,radius,c,border);}
    float text(float x,float y,const std::string &s,int style,Color c,float align=0){return p.text(x*k,y*k,s,style,c,align);}
    float length(const std::string &s,int style)const{return p.length(s,style);}
    void line(float x0,float y0,float x1,float y1,float thick,Color c,bool round=true){p.line(x0*k,y0*k,x1*k,y1*k,thick,c,round);}
    void arc(float x,float y,float radius,float thick,float from,float sweep,Color c){p.arc(x*k,y*k,radius,thick,from,sweep,c);}
    void disc(float x,float y,float radius,Color c){p.disc(x*k,y*k,radius,c);}
    // The middle of a line of text of this style sits at y.
    float centred(float x,float y,const std::string &s,int style,Color c,float align=0){return text(x,y+.36f*fonts()[style].size,s,style,c,align);}

    // Shorten a text that does not fit.
    std::string fit(std::string s,int style,float width)const{
        if(length(s,style)<=width)return s;
        // A letter may consist of several bytes, of which the first one goes last.
        while(!s.empty() && length(s+"…",style)>width){while(s.size()>1 && (s.back()&0xc0)==0x80)s.pop_back();s.pop_back();}
        return s+"…";
    }
    void lock(float x,float y,Color c){box(x-9,y-3,18,14,3.5f,c);arc(x,y-3,6,2.6f,pi,pi,c);}
    void star(float x,float y,float r,Color c){
        for(int n=0;n<5;n++){
            const float a=-.5f*pi+n*.4f*pi,b=a+.8f*pi;
            line(x+r*std::cos(a),y+r*std::sin(a),x+r*std::cos(b),y+r*std::sin(b),r*.30f,c);
        }
        disc(x,y,r*.46f,c);
    }
    void arrow(float x,float y,int way,Color c){       // 0 up, 1 right, 2 down, 3 left
        const float a=(way-1)*.5f*pi,cs=std::cos(a),sn=std::sin(a);
        auto at=[&](float u,float v){return std::pair<float,float>(x+u*cs-v*sn,y+u*sn+v*cs);};
        const auto tip=at(6,0),tail=at(-6,0),one=at(1,-5),two=at(1,5);
        line(tail.first,tail.second,tip.first,tip.second,2.6f,c);line(one.first,one.second,tip.first,tip.second,2.6f,c);line(two.first,two.second,tip.first,tip.second,2.6f,c);
    }

    // What the keys do, at the bottom left.
    void hints(const std::vector<Hint> &all,float x,float y){
        static const std::array<const char *,4> ways={"up","right","down","left"};
        for(const auto &hint:all){
            const float begin=x;
            auto cap=[&](const std::string &label,int way){
                const float width=way<0?std::max(34.f,length(label,Key)+22):34;
                box(x,y-17,width,34,9,ink(.55f));box(x,y-17,width,34,9,white(.38f),1.5f);
                if(way<0)centred(x+.5f*width,y,label,Key,white(),.5f);else {arrow(x+17,y,way,white());reach(x-3,y-26,width+6,52,-1,ways[(size_t)way]);}
                x+=width+6;
            };
            for(const auto &key:hint.keys){
                const auto way=std::find(ways.begin(),ways.end(),key);
                if(way!=ways.end())cap("",(int)(way-ways.begin()));
                else if(key=="arrows")for(int n:{3,0,2,1})cap("",n);
                else cap(key=="enter"?"Enter":key=="escape"?"Esc":key=="letters"?"A – Z":key,-1);
            }
            x+=6;x+=centred(x,y,hint.text,HintText,white(.88f));
            // A key with a text is as good as a button.
            if(hint.keys.size()==1 && (hint.keys[0]=="enter" || hint.keys[0]=="escape"))reach(begin-12,y-30,x-begin+24,60,-1,hint.keys[0]);
            x+=34;
        }
    }

    // How loud: ten steps. The arrows on both sides of the chosen one can be clicked.
    static constexpr float bar=10*19-5,barRoom=bar+2*44;
    void level(double part,float right,float y,bool chosen){
        const float x=right-44-bar;const int full=(int)std::lround(part*10);
        for(int n=0;n<10;n++)box(x+n*19,y-11,14,22,4,n<full?white(chosen?1:.78f):white(chosen?.34f:.20f));
        if(!chosen)return;
        arrow(x-24,y,3,white(full>0?1:.4f));arrow(right-20,y,1,white(full<10?1:.4f));
        reach(x-44,y-30,42,60,-1,"left");reach(right-42,y-30,42,60,-1,"right");
    }

    // A list. The marker slides to the chosen row.
    void list(const std::vector<Row> &rows,int selected,double at,float x,float y,float width,float step){
        box(x,y,width,rows.size()*step+24,26,ink(tone));
        if(selected>=0){
            const float n=(float)std::clamp(at<0?(double)selected:at,0.,(double)rows.size()-1);
            box(x+12,y+12+n*step+3,width-24,step-6,17,hot());
        }
        for(size_t n=0;n<rows.size();n++){
            const auto &row=rows[n];const float middle=y+12+(n+.5f)*step;const Color c=row.locked?white(.36f):white();
            float room=width-76;
            if(row.level>=0){level(row.level,x+width-18,middle,(int)n==selected);room-=barRoom;}
            if(!row.locked)reach(x,middle-.5f*step,width,step,(int)n);
            if(!row.value.empty())room-=centred(x+width-38,middle,row.value,RowValue,(int)n==selected?white():white(.78f),1)+24;
            if(row.locked){lock(x+width-48,middle,white(.36f));room-=40;}
            centred(x+38,middle,fit(row.text,RowText,room),RowText,c);
        }
    }
    // The same side by side, with equal gaps between the texts, or if there is no room, each as wide as the others.
    void strip(const std::vector<Row> &rows,int selected,double at,float x,float y,float width,float height=76,int before=0,bool keys=true){
        const size_t count=std::max<size_t>(rows.size(),1);const float all=width-24;
        const auto more=[](const Row &row){return row.locked || row.way>=0?32.f:0.f;};      // for the lock, or the arrow
        std::vector<float> wide(count,0.f),edge(count+1,x+12);float used=0;
        for(size_t n=0;n<rows.size();n++)used+=wide[n]=length(rows[n].text,RowText)+more(rows[n]);
        const float gap=(all-used)/count;const bool equal=gap<24;
        const int shown=7;
        if(gap<20 && selected>=0 && (int)rows.size()>shown){
            // Not all of them have room: here are those around the chosen one, and an arrow says that there are more.
            const int first=std::clamp(selected-shown/2,0,(int)rows.size()-shown);
            std::vector<Row> some(rows.begin()+first,rows.begin()+first+shown);
            if(first>0 && !some.front().locked)some.front().way=3;
            if(first+shown<(int)rows.size() && !some.back().locked)some.back().way=1;
            return strip(some,selected-first,at<0?at:at-first,x,y,width,height,before+first,keys);
        }
        for(size_t n=0;n<count;n++)edge[n+1]=edge[n]+(equal?all/count:wide[n]+gap);
        box(x,y,width,height+24,26,ink(tone));
        if(selected>=0){
            const float n=(float)std::clamp(at<0?(double)selected:at,0.,(double)count-1);const size_t from=std::min((size_t)n,count-1),to=std::min(from+1,count-1);
            const float t=n-from,left=edge[from]+t*(edge[to]-edge[from]),right=edge[from+1]+t*(edge[to+1]-edge[from+1]);
            box(left+3,y+12,right-left-6,height,17,keys?hot():white(.20f));
        }
        for(size_t n=0;n<rows.size();n++){
            const auto &row=rows[n];const float step=edge[n+1]-edge[n],middle=edge[n]+.5f*step,line=y+12+.5f*height;const Color c=row.locked?white(.36f):white();
            if(!row.locked)reach(edge[n],y,step,height+24,before+(int)n);
            const bool back=row.way==3;const float side=.5f*more(row)*(back?1:-1);
            const std::string s=fit(row.text,RowText,step-more(row)-28);const float size=length(s,RowText);
            centred(middle+side,line,s,RowText,c,.5f);
            if(row.locked)lock(middle+.5f*size+4,line,white(.36f));
            else if(row.way>=0)arrow(middle+(back?-1:1)*(.5f*size+4),line+1,row.way,white(.8f));
        }
    }

    // Figures in a grid of columns, and how tall it is.
    float facts(const std::vector<Fact> &all,float x,float y,float width,int columns){
        if(all.empty())return 0;
        const int lines=((int)all.size()+columns-1)/columns;
        const bool levels=std::any_of(all.begin(),all.end(),[](const Fact &f){return f.level>=0;});
        const float step=levels?104:86,room=width-56,tall=lines*step+30;
        // Two equal columns, unless something in the first needs more than its half.
        float column=room/columns;
        if(columns==2)for(size_t n=0;n<all.size();n+=2)column=std::max(column,std::min(length(all[n].value,Data)+30,room-160));
        box(x,y,width,tall,26,ink(tone));
        for(size_t n=0;n<all.size();n++)figure(all[n],x+32+(n%columns)*column,y+18+(n/columns)*step,(n%columns?room-column:column)-24);
        return tall;
    }
    void figure(const Fact &fact,float x,float y,float width,Color c=white()){
        text(x,y+26,fit(fact.label,Label,width),Label,white(.80f*c.a));
        if(fact.stars)for(int n=0;n<3;n++)star(x+13+n*34,y+50,13,n<fact.stars?hot():Color{.36f,.39f,.44f,1});
        else {
            const float used=text(x,y+60,fit(fact.value,Data,width),Data,c);
            if(!fact.note.empty())text(x+used+14,y+60,fact.note,Note,white(.72f*c.a));
        }
        if(fact.level>=0)for(int n=0;n<5;n++)box(x+n*34,y+74,28,7,3.5f,n<(int)std::lround(fact.level*5)?hot():white(.22f));
    }

    // The way around a course, as large as it fits, with a dot that moves along.
    void map(const std::vector<std::array<float,2>> &way,double along,float x,float y,float size,float thick){
        if(way.size()<3)return;
        auto at=[&](size_t n){const auto &p=way[n%way.size()];return std::array<float,2>{x+p[0]*size,y+p[1]*size};};
        for(int pass=0;pass<2;pass++)for(size_t n=0;n<way.size();n++){
            const auto a=at(n),b=at(n+1);
            line(a[0],a[1],b[0],b[1],pass?thick:thick+7,pass?white(.95f):ink(.62f));
        }
        if(along<0)return;
        const double place=along*(double)way.size();const size_t n=(size_t)place;const float part=(float)(place-(double)n);
        const auto a=at(n),b=at(n+1);const float px=a[0]+(b[0]-a[0])*part,py=a[1]+(b[1]-a[1])*part;
        disc(px,py,thick*1.7f+3,ink(.85f));disc(px,py,thick*1.7f,hot());
    }

    void icon(const std::string &name,float x,float y,Color c){
        const float t=6;
        if(name=="arcade"){
            line(x-34,y-44,x-34,y+46,t,c);
            for(int j=0;j<3;j++)for(int i=0;i<4;i++)if((i+j)%2==0)box(x-28+i*18,y-44+j*18,18,18,1,c);
            box(x-29.5f,y-45.5f,75,57,3,c,3);
        }else if(name=="cup"){
            line(x-28,y-44,x+28,y-44,t,c);line(x-28,y-44,x-28,y-18,t,c);line(x+28,y-44,x+28,y-18,t,c);arc(x,y-18,28,t,0,pi,c);
            arc(x-29,y-26,14,t-1,.5f*pi,pi,c);arc(x+29,y-26,14,t-1,-.5f*pi,pi,c);
            line(x,y+12,x,y+36,t,c);line(x-24,y+42,x+24,y+42,t+2,c);
        }else if(name=="clock"){
            arc(x,y+6,38,t,0,2*pi,c);line(x,y-44,x,y-34,t,c);line(x-10,y-48,x+10,y-48,t,c);line(x+30,y-30,x+36,y-36,t,c);
            line(x,y+6,x,y-14,t,c);line(x,y+6,x+14,y+14,t,c);
        }else if(name=="players"){
            for(float side:{-1.f,1.f}){arc(x+side*24,y-20,15,t,0,2*pi,c);arc(x+side*24,y+38,24,t,pi,pi,c);line(x+side*48,y+38,x+side*3,y+38,t,c);}
        }else{
            arc(x,y,24,t+2,0,2*pi,c);
            for(int n=0;n<8;n++){const float a=n*.25f*pi;line(x+30*std::cos(a),y+30*std::sin(a),x+40*std::cos(a),y+40*std::sin(a),12,c,false);}
        }
    }
};

// These pages lie over a race, which stays in sight.
inline bool overRace(const std::string &screen){return screen=="pause" || screen=="finish" || screen=="result";}

inline Page paint(const Values &v,const RaceHud::Sheet &sheet,float width,float height){
    Sketch s(sheet,width,height);
    const float w=s.w,h=s.h,right=w-margin,foot=h-68;
    Page page;
    const bool pause=v.screen=="pause",result=v.screen=="result";

    if(v.screen=="loading" || v.screen=="start"){
        const bool start=v.screen=="start";     // of the game, not of a race
        s.text(margin+4,h-(start?204:250),v.over,Over,white(.9f));
        s.text(margin-(start?2:4),h-120,v.title,start || !sheet.find(Big,v.title)?Title:Big,white());
        // Nobody knows how long it takes: a light that runs along a line.
        const float length=420,part=110,x=(float)std::fmod(v.time*.55,1.)*(length+part)-part;
        s.line(margin+4,h-78,margin+4+length,h-78,5,white(.24f));
        const float from=std::max(0.f,x),to=std::min(length,x+part);
        if(to>from)s.line(margin+4+from,h-78,margin+4+to,h-78,5,hot());
        page.quads=s.p.finish();page.targets=std::move(s.targets);return page;
    }
    if(pause){
        const bool values=std::any_of(v.rows.begin(),v.rows.end(),[](const Row &r){return !r.value.empty() || r.level>=0;});
        const float step=82,wide=values?700:520,tall=v.rows.size()*step+24,top=.5f*(h-tall)+40;
        s.box(-4,-4,w+8,h+8,0,ink(.50f));
        s.text(.5f*w,top-44,v.title,Title,white(),.5f);
        s.list(v.rows,v.selected,v.at,.5f*(w-wide),top,wide,step);
        s.hints(v.hints,margin,foot);
        page.quads=s.p.finish();page.targets=std::move(s.targets);return page;
    }
    if(v.screen=="finish"){
        s.reach(0,0,w,h,-1,"enter");
        // The place, or the time of a race against the clock.
        const bool place=!v.title.empty() && v.title.find(':')==std::string::npos,won=v.title=="1st"||v.title=="Platz 1";     // then the wreath says it
        const float wide=600,tall=won?500:place?372:284,x=.5f*(w-wide),y=.40f*h-.5f*tall,each=(wide-60)/std::max<size_t>(v.facts.size(),1);
        s.box(x,y,wide,tall,32,ink(.56f));
        s.text(.5f*w,y+58,v.over,Over,white(.92f),.5f);
        if(won)RaceHud::laurel(s.p,.5f*w*s.k,(y+206)*s.k,112,(float)v.laurel);
        s.text(.5f*w,y+(won?260:place?196:146),won?"1":v.title,place?Big:Title,white(),.5f);
        s.line(x+44,y+tall-122,x+wide-44,y+tall-122,2,white(.20f));
        for(size_t n=0;n<v.facts.size();n++){
            const float middle=x+30+(n+.5f)*each;
            s.text(middle,y+tall-78,v.facts[n].label,Label,white(.80f),.5f);s.text(middle,y+tall-42,v.facts[n].value,Data,white(),.5f);
        }
        page.quads=s.p.finish();page.targets=std::move(s.targets);return page;
    }
    if(result)s.box(-4,-4,w+8,h+8,0,ink(.36f));

    // ---- where we are
    if(!v.over.empty())s.text(margin+3,112,v.over,Over,white(.9f));
    if(!v.title.empty())s.text(margin-2,186,v.title,Title,white());
    const float top=236,column=720;                 // the right-hand side
    auto show=[&](float x,float y,float wide){
        const float tall=wide*9/16;
        page.window={std::round(x*s.k),std::round(y*s.k),std::round(wide*s.k),std::round(tall*s.k),26*s.k,true};
        s.box(x,y,wide,tall,26,white(.20f),2);
        s.map(v.map,v.along,x+wide-26-150,y+tall-26-150,150,4);
        return tall;
    };

    if(!v.cards.empty()){
        const float gap=22,each=(w-2*margin-gap*(v.cards.size()-1))/v.cards.size(),tall=330,y=.5f*h-110;
        for(size_t n=0;n<v.cards.size();n++){
            const auto &card=v.cards[n];const float x=margin+n*(each+gap);const bool chosen=(int)n==v.selected;
            s.reach(x,y,each,tall,(int)n);
            s.box(x,y,each,tall,28,chosen?hot():ink(tone));
            s.icon(card.icon,x+.5f*each,y+126,white(chosen?1:.92f));
            s.centred(x+.5f*each,y+tall-72,s.fit(card.text,CardText,each-32),CardText,white(),.5f);
        }
        if(v.selected>=0 && v.selected<(int)v.cards.size())s.text(margin+4,y+tall+64,v.cards[v.selected].note,Mode,white(.95f));
    }
    if(v.grid){
        const auto &g=*v.grid;const float cell=112,row=100,x0=margin,y0=top;
        s.box(x0,y0,7*cell+24,4*row+24,26,ink(tone));
        for(int n=0;n<28;n++){
            const float x=x0+12+(n%7+.5f)*cell,y=y0+12+(n/7+.5f)*row;const bool chosen=n==g.cursor;
            s.reach(x-.5f*cell,y-.5f*row,cell,row,n);
            if(chosen)s.box(x-.5f*cell+3,y-.5f*row+3,cell-6,row-6,17,hot());
            const Color c=white(chosen?1:.9f);
            if(n<26)s.centred(x,y,std::string(1,(char)('A'+n)),Letter,c,.5f);
            else if(n==26){s.line(x-20,y,x+20,y,5,c);s.line(x-20,y,x-6,y-14,5,c);s.line(x-20,y,x-6,y+14,5,c);}
            else {s.line(x-18,y+2,x-6,y+14,5,c);s.line(x-6,y+14,x+20,y-14,5,c);}
        }
        const float slot=196,x1=right-3*slot-2*18,y1=y0+60;
        for(int n=0;n<3;n++){
            const float x=x1+n*(slot+18);
            s.box(x,y1,slot,232,26,ink(n==g.typed?.62f:tone));
            if(n==g.typed)s.box(x,y1,slot,232,26,hot(),4);
            s.centred(x+.5f*slot,y1+116,g.letters[n],Typed,white(n<g.typed||g.typed==0?1:.34f),.5f);
        }
    }

    const bool shows=v.course,aside=shows || v.stage>=0 || !v.facts.empty();
    // The car on show stands in the open. A picture gets the right-hand side,
    // with the figures below it, or on the left if the list runs along the bottom.
    const float tall=shows?show(right-column,top,column)+20:0;
    if(v.stage>=0 && !shows)s.facts(v.facts,right-(v.facts.size()>2?520:470),112,v.facts.size()>2?520:470,v.facts.size()>2?2:1);
    else if(v.across || (v.rows.empty() && shows))s.facts(v.facts,margin,top,620,2);
    else s.facts(v.facts,right-column,top+tall,column,2);
    if(!v.rows.empty()){
        if(v.across)s.strip(v.rows,v.selected,v.upper?-1:v.at,margin,foot-150,w-2*margin,76,0,!v.upper);
        else {
            const bool values=std::any_of(v.rows.begin(),v.rows.end(),[](const Row &r){return !r.value.empty() || r.level>=0;});
            const float room=foot-70-top-24,step=std::min(84.f,room/v.rows.size());
            s.list(v.rows,v.selected,v.at,margin,top,values?(aside?760:1000):540,step);
        }
    }
    if(!v.tiles.empty()){
        const float each=300,tall=132,gap=16;
        for(size_t n=0;n<v.tiles.size();n++){
            const auto &tile=v.tiles[n];const float x=margin+(n%2)*(each+gap),y=top+(n/2)*(tall+gap);
            const bool chosen=(int)n==v.tile,button=tile.label.empty();const float high=button?76:tall;
            if(chosen && v.editing){s.reach(x+each-84,y+40,38,64,-1,"left");s.reach(x+each-46,y+40,46,64,-1,"right");}
            s.reach(x,y,each,high,(int)n);
            s.box(x,y,each,high,22,chosen && (button||v.editing)?hot():ink(chosen?.62f:tone));
            if(chosen && !button && !v.editing)s.box(x,y,each,high,22,hot(),4);
            if(button){s.centred(x+.5f*each,y+.5f*high,tile.value,RowText,white(),.5f);continue;}
            s.text(x+28,y+42,tile.label,Label,white(.85f));
            s.text(x+28,y+82,tile.value,Data,white());
            if(tile.level>=0)for(int i=0;i<5;i++)s.box(x+28+i*49,y+100,42,8,4,i<(int)std::lround(tile.level*5)?(chosen && v.editing?white():hot()):white(.22f));
            if(chosen && v.editing){s.arrow(x+each-64,y+72,3,white());s.arrow(x+each-34,y+72,1,white());}
        }
    }
    if(v.table){
        const auto &t=*v.table;const float y0=v.choices.empty()||result?top:top+124,step=result?58:64;
        const int all=(int)t.rows.size(),fits=std::max(1,(int)((foot-(result?180:60)-y0-24)/step)),shown=std::min(all,fits);
        const int first=std::clamp(t.selected-shown/2,0,std::max(0,all-shown));
        const float wide=v.facts.empty()?w-2*margin:w-2*margin-column-24;
        const bool points=std::any_of(t.rows.begin(),t.rows.end(),[](const auto &row){return !row[4].empty();});
        const float last=margin+wide-42,timed=last-(points?150:0);
        if(shown)s.box(margin,y0,wide,shown*step+24,26,ink(tone));
        for(int n=0;n<shown;n++){
            const auto &row=t.rows[first+n];const float y=y0+12+(n+.5f)*step;const bool chosen=first+n==t.selected;
            const int player=first+n<(int)t.players.size()?t.players[first+n]:0;
            if(chosen || player)s.box(margin+12,y-.5f*step+3,wide-24,step-6,17,RaceHud::playerColor(player));
            if(row[0]=="1"){RaceHud::laurel(s.p,(margin+63)*s.k,y*s.k,17.5f,(float)v.laurel,chosen||player);s.centred(margin+63,y,row[0],Key,white(),.5f);}
            else s.centred(margin+72,y,row[0],RowValue,white(chosen||player?1:.72f),1);
            s.centred(margin+112,y,row[1],Name,white());
            s.centred(margin+(points?.36f:.46f)*wide,y,row[2],RowValue,white(chosen||player?1:.82f));
            s.centred(timed,y,row[3],RowValue,white(),1);
            if(points)s.centred(last,y,row[4],RowValue,white(),1);
        }
        if(all>shown){
            const float x=margin+wide+12,tall=shown*step+24-32,part=tall*shown/all;
            s.line(x,y0+16,x,y0+16+tall,5,white(.2f));s.line(x,y0+16+tall*first/all,x,y0+16+tall*first/all+part,5,white(.85f));
        }
    }
    if(!v.choices.empty()){
        // Above a list of scores these are its headings, elsewhere they are what to do next.
        if(v.table && !result)s.strip(v.choices,v.choice,v.at,margin,top,w-2*margin,70);
        else if(!v.rows.empty())s.strip(v.choices,v.choice,v.upper?v.at:-1,margin,foot-266,w-2*margin,76,(int)v.rows.size(),v.upper);
        else s.strip(v.choices,v.choice,v.at,margin,foot-150,std::min(w-2*margin,360.f*v.choices.size()));
    }
    s.hints(v.hints,margin,foot);
    if(v.dialog){
        // Its boxes have to cover the letters of the page, so it is a page of its own.
        page.quads=s.p.finish();
        Sketch d(sheet,width,height);
        const float wide=720,tall=270,x=.5f*(w-wide),y=.5f*(h-tall);
        d.box(-4,-4,w+8,h+8,0,ink(.62f));d.box(x,y,wide,tall,30,ink(.96f));d.box(x,y,wide,tall,30,white(.16f),2);
        d.centred(.5f*w,y+82,v.dialog->text,RowText,white(),.5f);
        const size_t n=std::max<size_t>(v.dialog->options.size(),1);const float each=(wide-80-16*(n-1))/n;
        for(size_t i=0;i<v.dialog->options.size();i++){
            const float at=x+40+i*(each+16);
            d.reach(at,y+150,each,80,(int)i);
            d.box(at,y+150,each,80,18,(int)i==v.dialog->selected?hot():white(.14f));d.centred(at+.5f*each,y+190,v.dialog->options[i],RowText,white(),.5f);
        }
        const auto more=d.p.finish();page.quads.insert(page.quads.end(),more.begin(),more.end());
        page.targets=std::move(d.targets);
        return page;
    }
    page.quads=s.p.finish();page.targets=std::move(s.targets);
    return page;
}

} // namespace MenuHud
