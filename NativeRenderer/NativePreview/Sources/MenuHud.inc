// SPDX-License-Identifier: GPL-3.0-only
// The system's side of the menus: pages from the bridge, the paintings behind
// them, and the piece of the original picture that some pages show.
// MenuHud.hpp decides what goes where.
#include "MenuHud.hpp"

// The bridge writes these pages itself. A page that does not follow the rules
// means that app and bridge do not belong together.
static std::optional<MenuHud::Values> menuFromJSON(id value) {
    if(![value isKindOfClass:NSDictionary.class])return {};
    auto text=[](id from,NSUInteger most=64)->std::string{
        if(!from || from==NSNull.null)return {};
        if(![from isKindOfClass:NSString.class] || [from length]>most)throw std::runtime_error("Invalid menu text");
        return [from UTF8String]?:"";
    };
    auto number=[](id from,double low,double high,double none)->double{
        if(!from || from==NSNull.null)return none;
        if(![from isKindOfClass:NSNumber.class] || !std::isfinite([from doubleValue]) || [from doubleValue]<low || [from doubleValue]>high)
            throw std::runtime_error("Invalid menu value");
        return [from doubleValue];
    };
    auto list=[](id from,NSUInteger most,Class kind)->NSArray *{
        if(!from || from==NSNull.null)return @[];
        if(![from isKindOfClass:NSArray.class] || [from count]>most)throw std::runtime_error("Invalid menu list");
        for(id item in from)if(![item isKindOfClass:kind])throw std::runtime_error("Invalid menu list");
        return from;
    };
    NSDictionary *j=value;
    MenuHud::Values v;
    v.screen=text(j[@"screen"]);v.title=text(j[@"title"]);v.over=text(j[@"over"]);
    for(NSDictionary *card in list(j[@"cards"],8,NSDictionary.class))v.cards.push_back({text(card[@"icon"]),text(card[@"text"]),text(card[@"note"],128)});
    auto rows=[&](id from,std::vector<MenuHud::Row> &to){
        for(NSDictionary *row in list(from,16,NSDictionary.class))to.push_back({text(row[@"text"]),text(row[@"value"]),(bool)[row[@"locked"] isEqual:@YES]});
    };
    rows(j[@"rows"],v.rows);rows(j[@"choices"],v.choices);
    auto facts=[&](id from,std::vector<MenuHud::Fact> &to){
        for(NSDictionary *fact in list(from,16,NSDictionary.class))
            to.push_back({text(fact[@"label"]),text(fact[@"value"]),text(fact[@"note"]),(int)number(fact[@"stars"],0,3,0),number(fact[@"level"],0,1,-1)});
    };
    facts(j[@"facts"],v.facts);facts(j[@"tiles"],v.tiles);
    for(NSArray *hint in list(j[@"hints"],8,NSArray.class)){
        MenuHud::Hint h;
        for(id part in list(hint,8,NSString.class))h.keys.push_back(text(part));
        if(h.keys.empty())continue;
        h.text=h.keys.back();h.keys.pop_back();v.hints.push_back(h);
    }
    v.selected=(int)number(j[@"selected"],-1,63,-1);v.choice=(int)number(j[@"choice"],-1,63,-1);v.tile=(int)number(j[@"tile"],-1,63,-1);
    v.across=[j[@"across"] isEqual:@YES];v.editing=[j[@"editing"] isEqual:@YES];
    v.stage=(int)number(j[@"stage"],-1,63,-1);v.track=(int)number(j[@"track"],0,6,2);v.night=![j[@"night"] isEqual:@NO];
    if(NSDictionary *grid=j[@"grid"];[grid isKindOfClass:NSDictionary.class]){
        MenuHud::Grid g;g.cursor=(int)number(grid[@"cursor"],0,27,0);g.typed=(int)number(grid[@"typed"],0,3,0);
        NSArray *letters=list(grid[@"letters"],3,NSString.class);
        for(NSUInteger n=0;n<letters.count;n++)g.letters[n]=text(letters[n],1);
        v.grid=g;
    }
    if(NSDictionary *table=j[@"table"];[table isKindOfClass:NSDictionary.class]){
        MenuHud::Table t;t.selected=(int)number(table[@"selected"],-1,63,-1);
        for(NSArray *row in list(table[@"rows"],32,NSArray.class)){
            std::array<std::string,5> cells;NSArray *items=list(row,5,NSString.class);
            for(NSUInteger n=0;n<items.count;n++)cells[n]=text(items[n]);
            t.rows.push_back(cells);
        }
        for(id player in list(table[@"players"],32,NSNumber.class))t.players.push_back((int)number(player,0,2,0));
        v.table=t;
    }
    if(NSDictionary *dialog=j[@"dialog"];[dialog isKindOfClass:NSDictionary.class]){
        MenuHud::Dialog d;d.text=text(dialog[@"text"]);d.selected=(int)number(dialog[@"selected"],0,7,0);
        for(NSString *option in list(dialog[@"options"],4,NSString.class))d.options.push_back(text(option));
        v.dialog=d;
    }
    NSArray *picture=list(j[@"picture"],4,NSNumber.class);
    if(picture.count==4){
        for(int n=0;n<4;n++)v.picture[n]=(float)number(picture[n],0,n%2?480:640,0);
        if(v.picture[0]+v.picture[2]>640 || v.picture[1]+v.picture[3]>480)throw std::runtime_error("Menu picture outside the original");
    }
    return v;
}

// Match the structures of the same names in World.metal.
struct MenuPainting { float4 part,look; };      // rows of the painting and its shape; brightness, softness, drift from -1 to 1, 0 without one
struct MenuBackdrop { float4 view;MenuPainting now,before; };      // aspect of the screen, share of the new painting
struct MenuPicture { float4 rect,part;float4 round; };

struct MenuPages {
    id<MTLRenderPipelineState> backdrop=nil,picture=nil;
    RaceHudCanvas canvas;
    struct Behind { id<MTLTexture> art=nil;MenuPainting painting={};NSString *name=nil; } now,before;
    double changed=0,last=0,marker=-1,started=0,opened=0,drawn=0;
    std::string marked,open;
    NSString *wanted=nil;
    uint64_t parts=0,paintings=0;

    bool ready()const{return backdrop && picture && canvas.glyphs;}

    // The painting of a course by day or by night. Two courses share a file
    // with both, day above night. The stadium has one light for everything.
    static Behind behind(int track,bool night) {
        const auto art=courseArt(track);
        Behind b;b.name=track==2 && night?@"moonlight.png":art.sky;
        const bool pair=track!=2 && track!=6;
        // Its first and last rows belong to neighbours, and a square painting is cut to its lower part.
        const float inset=.035f,height=pair?.5f:1.f,top=pair && night?.5f:0.f;
        b.painting.part=(float4){top+height*inset,height*(1-2*inset),0,track==2?.80f:.5f};
        b.painting.look=(float4){track==6?.50f:night?.92f:.78f,track==6?2.6f:0.f,0,1};
        return b;
    }

    void show(id<MTLTexture> art,Behind next) {
        next.art=art;next.painting.part.z=(float)art.width/(art.height*next.painting.part.y);
        before=now;now=next;changed=nowSeconds();paintings++;
    }

    // The marker of a list needs a moment for its way.
    double follow(const MenuHud::Values &v) {
        const int aim=!v.rows.empty()?v.selected:v.choice;
        const std::string list=v.screen+v.title+std::to_string(v.rows.size())+"/"+std::to_string(v.choices.size());
        const double time=nowSeconds(),gone=time-last;last=time;
        if(aim<0 || list!=marked || marker<0 || gone>.5)marker=aim;
        else marker+=(aim-marker)*(1-exp(-gone/.045));
        marked=list;
        return marker;
    }

    void drawBackdrop(id<MTLRenderCommandEncoder> e,id<MTLSamplerState> sampler,id<MTLTexture> nothing,float width,float height) {
        const float share=before.art?(float)std::clamp((nowSeconds()-changed)/.35,0.,1.):1.f;
        if(share>=1)before={};
        MenuBackdrop u={(float4){width/height,share,0,0},now.painting,before.painting};
        // From one side to the other and back in five minutes.
        const float drift=(float)sin(nowSeconds()*2*M_PI/300);
        u.now.look.z=u.before.look.z=drift;
        if(!now.art)u.now.look.w=0;
        if(!before.art)u.before.look.w=0;
        [e setRenderPipelineState:backdrop];[e setCullMode:MTLCullModeNone];
        [e setFragmentSamplerState:sampler atIndex:0];
        [e setFragmentTexture:now.art?:nothing atIndex:0];[e setFragmentTexture:before.art?:nothing atIndex:1];
        FramebufferUniforms quad{(float4){0,0,1,1},(float4){0,0,1,1}};
        [e setVertexBytes:&quad length:sizeof(quad) atIndex:0];[e setFragmentBytes:&u length:sizeof(u) atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
    }

    // stage: the car of the page stands in the scene already.
    void draw(id<MTLRenderCommandEncoder> e,id<MTLDevice> device,id<MTLRenderPipelineState> shapes,id<MTLTexture> original,
              MenuHud::Values v,bool stage,float width,float height) {
        if(!started)started=nowSeconds();
        const double time=nowSeconds();
        v.time=time-started;v.at=follow(v);
        // The wreath of a first place grows when its page opens.
        if(v.screen+v.title!=open || time-drawn>.5){open=v.screen+v.title;opened=time;}
        drawn=time;v.laurel=std::clamp((time-opened-.2)/.9,0.,1.);
        if(stage)v.picture={0,0,0,0};
        const auto page=MenuHud::paint(v,canvas.sheet,width,height);
        parts=page.quads.size();
        if(page.picture.shown && original){
            const auto &f=page.picture;
            std::array<float,4> from=v.picture;
            if(from[2]<=0 || from[3]<=0)from={0,0,640,480};
            MenuPicture u={(float4){f.x,f.y,f.width,f.height},(float4){from[0]/640,from[1]/480,from[2]/640,from[3]/480},(float4){f.radius,0,0,0}};
            FramebufferUniforms quad{(float4){2*(f.x+f.width*.5f)/width-1,1-2*(f.y+f.height*.5f)/height,f.width/width,f.height/height},(float4){0,0,1,1}};
            [e setRenderPipelineState:picture];
            [e setVertexBytes:&quad length:sizeof(quad) atIndex:0];[e setFragmentBytes:&u length:sizeof(u) atIndex:0];
            [e setFragmentTexture:original atIndex:0];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6];
        }
        canvas.draw(e,device,shapes,page.quads,width,height);
    }
};
