// SPDX-License-Identifier: GPL-3.0-only
// The pages of the menus on paper: every text that is asked for is whole, in any width.
#include <cassert>
#include <cstdio>
#include <string>
#include "../Sources/MenuHud.hpp"

namespace {
bool whole(const std::string &s) {
    for(size_t n=0;n<s.size();){
        const unsigned char c=(unsigned char)s[n];const size_t size=c<0x80?1:c>>5==6?2:c>>4==14?3:c>>3==30?4:0;
        if(!size || n+size>s.size())return false;
        for(size_t k=1;k<size;k++)if((s[n+k]&0xc0)!=0x80)return false;
        n+=size;
    }
    return true;
}
}

int main() {
    RaceHud::german=true;
    MenuHud::names={"Jyväskylä"};
    RaceHud::Sheet sheet;sheet.scale=1;sheet.fonts=&MenuHud::fonts();
    for(int style=0;style<MenuHud::StyleCount;style++)for(const auto &token:MenuHud::fonts().tokens[style]){
        assert(whole(token));
        sheet.glyphs[{style,token}]={0,0,10,10,0,0,.55f*MenuHud::fonts()[style].size*(token.size()>3?token.size():1),0};
    }
    // What is no letter of ours comes here as well, as a part of a text beside another.
    sheet.kerning=[](const RaceHud::Face &,const std::string &a,const std::string &b){assert(whole(a) && whole(b));return 0.f;};
    assert(sheet.find(MenuHud::Big,"Jyväskylä"));
    MenuHud::Sketch sketch(sheet,1920,1080);
    int cut=0;
    for(const std::string text:{"Jyväskylä","ÄÖÜßäöü","Größe – ›››","a"})for(float width=0;width<400;width+=3){
        const std::string s=sketch.fit(text,MenuHud::RowText,width);
        assert(whole(s) && (s==text || sketch.length(s,MenuHud::RowText)<=width || s=="…"));cut+=s!=text;
    }
    MenuHud::Values v;v.screen="trial";v.across=v.course=true;v.title="Strecke";
    for(const char *name:{"China","Kanada","Italien","Arizona","Schweden","Wales","Stadion"})v.rows.push_back({name,"",name[0]=='S'});
    v.rows.push_back({"Colin McRae – Größe","",false,1});
    for(float width:{1024.f,1280.f,1920.f,3840.f}){
        const auto page=MenuHud::paint(v,sheet,width,width*.5625f);
        assert(!page.quads.empty() && page.targets.size()>=6);
    }
    // The chosen volume has an arrow on each side. They lie above the row, which can be clicked as well.
    v=MenuHud::Values{};v.screen="pause";v.title="Pause";v.selected=1;
    v.rows={{"Weiter","",false},{"Musik","",false,-1,.3},{"Geräusche","",false,-1,0}};
    for(float width:{1280.f,1920.f,3840.f}){
        const auto page=MenuHud::paint(v,sheet,width,width*.5625f);
        std::string arrows;size_t rows=0,above=0;
        for(const auto &t:page.targets){if(t.key=="left" || t.key=="right"){if(t.y>.3f*width*.5625f && t.y<.7f*width*.5625f){arrows+=t.key[0];above=rows;}}else if(t.item>=0)rows++;}
        assert(arrows=="lr" && rows==3 && above==1);
    }
    for(const char *title:{"Jyväskylä","Unbekannt"}){v=MenuHud::Values{};v.screen="loading";v.title=title;assert(!MenuHud::paint(v,sheet,1920,1080).quads.empty());}
    printf("Menu pages: %d texts cut, all letters whole\n",cut);
}
