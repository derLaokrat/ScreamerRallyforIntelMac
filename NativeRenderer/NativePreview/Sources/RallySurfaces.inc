// SPDX-License-Identifier: GPL-3.0-only
// Walls and grounds up close: a grain of the same material lies in the world
// (rallySurfaceFragment in World.metal). This file says what is made of what.

enum class Stuff { Plain,Asphalt,Gravel,Dirt,Sand,Grass,Heath,Snow,Ice,Paving,Masonry,Rock,Sandstone,Wood,Plaster };

struct StuffLook { NSString *grain; float tile,relief,contrast,gloss,uneven,wet; };    // the tile in units of the game; how it shines, and how much more so in the rain
static StuffLook stuffLook(Stuff stuff) {
    switch(stuff){
        case Stuff::Asphalt:return {@"grain-asphalt.png",640,.52f,.24f,.10f,.60f,1};
        case Stuff::Gravel:return {@"grain-gravel.png",900,.52f,.13f,.03f,.50f,.70f};
        case Stuff::Dirt:return {@"grain-dirt.png",760,.72f,.15f,.02f,.55f,.75f};
        case Stuff::Sand:return {@"grain-sand.png",820,.62f,.12f,.02f,.55f,.35f};
        case Stuff::Grass:return {@"grain-grass.png",780,.80f,.24f,0,.55f,.10f};
        case Stuff::Heath:return {@"grain-heath.png",900,.85f,.24f,0,.55f,.10f};
        case Stuff::Snow:return {@"grain-snow.png",560,.46f,.08f,.12f,.50f,0};
        case Stuff::Ice:return {@"grain-snow.png",900,.22f,.05f,.34f,.40f,0};
        case Stuff::Paving:return {@"grain-stone.png",620,.36f,.10f,.05f,.22f,.90f};
        case Stuff::Masonry:return {@"grain-stone.png",560,.34f,.10f,.02f,.18f,.30f};
        case Stuff::Rock:return {@"grain-stone.png",1100,.80f,.18f,.02f,.55f,.35f};
        case Stuff::Sandstone:return {@"grain-sandstone.png",1150,.75f,.16f,.01f,.55f,.25f};
        case Stuff::Wood:return {@"grain-wood.png",480,.32f,.13f,.03f,.25f,.60f};
        case Stuff::Plaster:return {@"grain-gravel.png",420,.12f,.04f,0,.15f,.20f};
        case Stuff::Plain:break;
    }
    return {nil,1,0,0,0,0,0};
}

// The library says what the largest surfaces of every course are made of, and
// which lettering and water has to stay as it is.
static std::optional<Stuff> namedStuff(id picture) {
    static NSDictionary<NSString *,NSNumber *> *names=@{@"plain":@((int)Stuff::Plain),@"asphalt":@((int)Stuff::Asphalt),@"gravel":@((int)Stuff::Gravel),
        @"dirt":@((int)Stuff::Dirt),@"sand":@((int)Stuff::Sand),@"grass":@((int)Stuff::Grass),@"heath":@((int)Stuff::Heath),@"snow":@((int)Stuff::Snow),
        @"ice":@((int)Stuff::Ice),@"paving":@((int)Stuff::Paving),@"masonry":@((int)Stuff::Masonry),@"rock":@((int)Stuff::Rock),
        @"sandstone":@((int)Stuff::Sandstone),@"wood":@((int)Stuff::Wood),@"plaster":@((int)Stuff::Plaster)};
    id name=[picture isKindOfClass:NSDictionary.class]?picture[@"stuff"]:nil;
    NSNumber *stuff=[name isKindOfClass:NSString.class]?names[name]:nil;
    return stuff?std::optional((Stuff)stuff.intValue):std::nullopt;
}

static Stuff rallyStuff(int track,id picture,bool ground) {
    if(const auto known=namedStuff(picture))return *known;
    if(track==2)switch(pictureRole(picture)){
        case PictureRole::Road:return Stuff::Gravel;
        case PictureRole::Limestone:return ground?Stuff::Paving:Stuff::Masonry;
        case PictureRole::Cliff:return Stuff::Rock;
        case PictureRole::Brick:case PictureRole::Wall:return Stuff::Masonry;
        case PictureRole::Timber:return Stuff::Wood;
        default:return ground?Stuff::Gravel:Stuff::Plain;
    }
    // Wales, Sweden, China, Canada, Italy, Arizona, the stadium.
    static const Stuff grounds[]={Stuff::Heath,Stuff::Snow,Stuff::Gravel,Stuff::Grass,Stuff::Dirt,Stuff::Sand,Stuff::Dirt};
    static const Stuff walls[]={Stuff::Plaster,Stuff::Plaster,Stuff::Plain,Stuff::Plaster,Stuff::Plaster,Stuff::Plain,Stuff::Plain};
    return ground?grounds[track]:walls[track];
}

// Matches the structure of the same name in World.metal.
struct RallySurface { float4 first,second,sun,rules,map,heights; };
struct RallyGrain { RallySurface look;Stuff stuff=Stuff::Plain;id<MTLTexture> one=nil,two=nil,above=nil; };

static float4 grainValues(const StuffLook &look) {return (float4){1/look.tile,look.relief,look.contrast,look.gloss};}

static RallyGrain rallyGrain(int track,Stuff stuff,const StuffLook &look,const StuffLook &cover,id<MTLTexture> one,id<MTLTexture> two) {
    const bool bare=stuff==Stuff::Grass || stuff==Stuff::Heath || stuff==Stuff::Sand || stuff==Stuff::Sandstone;
    const float3 sun=simd_normalize(track==6?(float3){.2f,.95f,.2f}:(float3){.46f,.72f,.52f});
    RallyGrain grain;grain.stuff=stuff;grain.one=one;grain.two=two;
    grain.look={grainValues(look),grainValues(cover),(float4){sun.x,sun.y,sun.z,track==6?.2f:.55f},
                (float4){track==1?2.f:bare?0.f:1.f,look.uneven,cover.uneven,look.wet},(float4){},(float4){}};
    return grain;
}

// Gives every solid surface of the course its grain. Batches keep a number.
static std::vector<RallyGrain> rallyGrains(int track,NSArray *pictures,std::vector<Batch> &batches,MTKTextureLoader *loader) {
    std::vector<RallyGrain> grains;
    if(track<0 || track>6)return grains;
    // Plants grow into nearly everything, and in Sweden there is snow on it.
    const Stuff covers=track==1?Stuff::Snow:track==0?Stuff::Heath:Stuff::Grass;
    const auto cover=stuffLook(covers);
    id<MTLTexture> two=rallyArt(cover.grain,loader);
    if(!two)return grains;
    std::map<std::pair<bool,Stuff>,int> numbers;
    for(auto &b:batches){
        if(b.blend || (b.alphaTest && !b.edge) || b.reflects || b.texture<0 || (NSUInteger)b.texture>=pictures.count)continue;
        // The land is bare earth or rock below its plants. In the desert and in the stadium nothing grows.
        static const Stuff lands[]={Stuff::Rock,Stuff::Rock,Stuff::Rock,Stuff::Rock,Stuff::Dirt,Stuff::Sand,Stuff::Dirt};
        const Stuff stuff=b.land?lands[track]:rallyStuff(track,pictures[(NSUInteger)b.texture],b.groundDetail);
        if(stuff==Stuff::Plain)continue;
        auto number=numbers.find({b.land,stuff});
        if(number==numbers.end()){
            const auto look=stuffLook(stuff);
            id<MTLTexture> one=rallyArt(look.grain,loader);
            if(!one)continue;
            const bool alone=b.land && track>=5;
            number=numbers.emplace(std::pair(b.land,stuff),(int)grains.size()).first;
            grains.push_back(rallyGrain(track,stuff,look,alone?look:cover,one,alone?one:two));
            if(alone)grains.back().look.rules.x=0;
        }
        b.grain=number->second;
    }
    return grains;
}

// Where walls stand on the ground. Reads the triangles at once and draws the
// map of the course beside the rest of the loading.
static std::future<RallyGround::Map> rallyGroundMap(const std::vector<RallyGrain> &grains,const std::vector<Batch> &batches,
                                                    const Vertex *vertices,const uint32_t *indices,const std::vector<float3> &line,std::vector<RallyGround::Shade> shades) {
    std::vector<RallyGround::Triangle> grounds,walls;std::vector<RallyGround::Corner> road;
    for(const float3 &point:line)road.push_back({point.x,point.y,point.z});
    if(!grains.empty())for(const auto &b:batches){
        if(b.land || b.blend || b.alphaTest || b.reflects || b.texture<0 || !b.placements.empty())continue;
        const Stuff stuff=b.grain<0?Stuff::Plain:grains.at((size_t)b.grain).stuff;
        const bool ground=b.groundDetail && stuff!=Stuff::Plain && stuff!=Stuff::Masonry && stuff!=Stuff::Wood && stuff!=Stuff::Plaster;
        for(size_t n=b.first;n+2<size_t(b.first)+b.count;n+=3){
            auto corner=[&](size_t k){const auto &v=vertices[indices[n+k]];return RallyGround::Corner{v.x,v.y,v.z};};
            const RallyGround::Triangle triangle={corner(0),corner(1),corner(2)};
            walls.push_back(triangle);
            if(ground)grounds.push_back(triangle);
        }
    }
    return std::async(std::launch::async,[grounds=std::move(grounds),walls=std::move(walls),road=std::move(road),shades=std::move(shades)]{return RallyGround::build(grounds,walls,road,2048,shades);});
}

// And what the camera behind a car must not dive into: everything solid.
static std::future<RallyArm::Ground> cameraGround(const std::vector<Batch> &batches,const Vertex *vertices,const uint32_t *indices,const std::vector<float3> &line,std::vector<RallyGround::Triangle> solid) {
    std::vector<RallyGround::Triangle> land;std::vector<RallyGround::Corner> road;
    for(const float3 &point:line)road.push_back({point.x,point.y,point.z});
    for(const auto &b:batches){
        if(b.blend || b.alphaTest || !b.placements.empty())continue;
        auto corner=[&](size_t k){const auto &v=vertices[indices[k]];return RallyGround::Corner{v.x,v.y,v.z};};
        for(size_t n=b.first;n+2<size_t(b.first)+b.count;n+=3)(b.land?land:solid).push_back({corner(n),corner(n+1),corner(n+2)});
    }
    return std::async(std::launch::async,[solid=std::move(solid),land=std::move(land),road=std::move(road)]{return RallyArm::Ground::build(solid,land,road);});
}

// flecks: how much of the sun comes through the crowns over a road, 0 to 1. It stands on top of the 1 that says: here is a map.
static void rallyShade(std::vector<RallyGrain> &grains,const RallyGround::Map &map,float flecks,id<MTLDevice> device) {
    if(map.empty())return;
    auto descriptor=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRG16Unorm width:(NSUInteger)map.width height:(NSUInteger)map.height mipmapped:NO];
    descriptor.storageMode=uploadStorage(device);
    id<MTLTexture> above=[device newTextureWithDescriptor:descriptor];
    if(!above)return;
    [above replaceRegion:MTLRegionMake2D(0,0,(NSUInteger)map.width,(NSUInteger)map.height) mipmapLevel:0 withBytes:map.pixels.data() bytesPerRow:(NSUInteger)map.width*4];
    const float4 place={map.left,map.top,1/map.texel,std::max(110/map.texel,1.f)},heights={map.lowest,map.range,1+flecks,0};
    for(auto &grain:grains){
        grain.above=above;
        grain.look.map=place;
        grain.look.heights=heights;
    }
}
