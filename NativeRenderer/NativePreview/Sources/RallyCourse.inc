// SPDX-License-Identifier: GPL-3.0-only
// A course with everything that belongs to it: road, houses and trees, the land
// around it, its sky by day, by night and in the rain, what the cars reflect there, and the
// dust and splinters in its colors. It is loaded once and then complete.

// ---- the sky: a painting that goes around the course a few times
struct Sky { id<MTLTexture> painting=nil;float horizon=.7f,turns=3; };
struct SkyArt { NSString *file;float horizon,turns; };      // the row of the horizon, as a share of the height
static constexpr size_t skyCount=3;                         // by day, by night, in the rain. In fog there is none to see
static size_t skyOf(Conditions::Light light) {return light==Conditions::Light::Night?1:light==Conditions::Light::Rain?2:0;}
static SkyArt skyArt(int track,size_t sky) {
    static const SkyArt days[]={{@"sky-wales-day.jpg",.6861f,3},{@"sky-sweden-day.jpg",.70f,3},{@"sky-china-day.jpg",.5926f,3},{@"sky-canada-day.jpg",.70f,3},
        {@"sky-italy-day.jpg",.69f,3},{@"sky-arizona-day.jpg",.625f,3},{@"sky-stadium.jpg",.72f,4}};
    static const SkyArt nights[]={{@"sky-wales-night.jpg",.6818f,3},{@"sky-sweden-night.jpg",.70f,3},{@"sky-china-night.jpg",.5816f,3},{@"sky-canada-night.jpg",.70f,3},
        {@"sky-italy-night.jpg",.69f,3},{@"sky-arizona-night.jpg",.625f,3},{@"sky-stadium.jpg",.72f,4}};
    static const SkyArt rains[]={{@"sky-wales-rain.jpg",.6861f,3},{},{@"sky-china-rain.jpg",.5926f,3},{@"sky-canada-rain.jpg",.70f,3},{@"sky-italy-rain.jpg",.69f,3},{},{}};
    if(sky==2 && rains[track].file)return rains[track];
    return (sky==1?nights:days)[track];
}

static constexpr int stadium=6;

// A course may bring a painting of its own, beside its pictures.
static NSString *ownSky(NSString *library,int track,size_t sky) {
    NSString *file=[library stringByAppendingPathComponent:[NSString stringWithFormat:@"course-%d/sky-%@.jpg",track,@[@"day",@"night",@"rain"][sky]]];
    return [NSFileManager.defaultManager fileExistsAtPath:file]?file:nil;
}

struct Course {
    int track=-1;
    id<MTLBuffer> vertices=nil,indices=nil,layers=nil;
    std::vector<Batch> batches;
    std::vector<id<MTLTexture>> pictures;
    id<MTLTexture> people=nil;                                  // on the stands of the stadium, a row in each layer
    DustPictures dust;
    std::vector<RallyGrain> grains;
    std::vector<RallyPlants::Plant> plants;                     // of a guest that has some with a shape of their own
    std::vector<RallyPlants::Kind> plantKinds;
    std::shared_ptr<const Terrain> terrain;                     // of a guest whose land is made of matters
    float4 air={0,0,0,0};                                       // in a wide land one sees it by day: its color, and how much of it lies over a unit
    float4 sun=Conditions::kNoon;                               // where it stands by day; more than 0 at the end is a golden evening
    std::array<Sky,skyCount> skies;                             // the last one only where it rains
    std::array<std::vector<id<MTLTexture>>,2> surroundings;     // what paint and windows reflect: outdoors first, then lamps and tunnels
    std::map<std::string,std::shared_ptr<Model>> effects;       // what else moves, by the names of the game
    std::vector<float3> line;                                   // along the road, once around
    RallyArm::Ground solid;                                     // where no camera can be
    float3 middle={0,0,0};float reach=1;                        // and how far everything goes from there
    uint64_t triangles=0;NSUInteger enlarged=0;double took=0;
};

// A road or a meadow: large, and mostly level.
static std::pair<double,double> levelShare(const Batch &b,const Mesh &mesh) {
    double level=0,total=0;
    auto corner=[&](size_t n){const auto &v=mesh.vertices[mesh.indices[n]];return (float3){v.x,v.y,v.z};};
    for(size_t n=b.first;n<(size_t)b.first+b.count;n+=3){
        const float3 normal=simd_cross(corner(n+1)-corner(n),corner(n+2)-corner(n));
        level+=std::fabs(normal.y);total+=simd_length(normal);
    }
    return {level,total};
}

// What lies on something else in the same plane (RallyLayers.hpp), computed beside the rest. The mesh has to stay until then.
static std::future<std::vector<float>> surfaceLayers(const std::vector<Batch> &batches,const Mesh &mesh) {
    std::vector<RallyLayers::Range> ranges;
    for(const Batch &b:batches)if(!b.land && b.placements.empty())ranges.push_back({b.first,b.count,b.doubleSided});
    return std::async(std::launch::async,[&mesh,ranges=std::move(ranges)]{
        return RallyLayers::find(&mesh.vertices.data()->x,sizeof(Vertex)/sizeof(float),mesh.vertices.size(),mesh.indices.data(),ranges);
    });
}

// Original frames of a moving thing, some of them mirrored.
static std::vector<float4x4> placementFrames(NSArray *frames) {
    std::vector<float4x4> result;
    if(!frames)return result;
    if(![frames isKindOfClass:NSArray.class] || !frames.count || frames.count>2048)throw std::runtime_error("Invalid moving thing");
    for(NSArray *values in frames){
        if(![values isKindOfClass:NSArray.class] || values.count!=12)throw std::runtime_error("Invalid step of a moving thing");
        float4x4 m=matrix_identity_float4x4;
        for(NSUInteger n=0;n<12;n++){
            if(![values[n] isKindOfClass:NSNumber.class] || !std::isfinite([values[n] floatValue]))throw std::runtime_error("Invalid step of a moving thing");
            if(n<9)m.columns[n%3][n/3]=[values[n] floatValue];
            else m.columns[3][n-9]=[values[n] floatValue];
        }
        result.push_back(m);
    }
    return result;
}

// ---- plants with a shape of their own (RallyPlants.hpp). Their models lie among
// the triangles of the course, but no surface has them.
static void readPlants(Course &course,NSDictionary *about,NSString *folder,const Mesh &mesh,NSUInteger pictures) {
    if(!about)return;
    if(![about isKindOfClass:NSDictionary.class] || ![about[@"kinds"] isKindOfClass:NSArray.class])throw std::runtime_error("Invalid plants");
    auto length=[](NSDictionary *from,NSString *name,float least){
        id value=from[name];
        if(![value isKindOfClass:NSNumber.class] || !std::isfinite([value floatValue]) || [value floatValue]<least || fabsf([value floatValue])>1e6f)throw std::runtime_error("Invalid size of a plant");
        return [value floatValue];
    };
    for(NSDictionary *j in about[@"kinds"]){
        if(![j isKindOfClass:NSDictionary.class] || ![j[@"parts"] isKindOfClass:NSArray.class])throw std::runtime_error("Invalid kind of plant");
        RallyPlants::Kind kind;
        kind.crowd=[j[@"crowd"] isEqual:@YES];
        if(kind.crowd?!j[@"afar"]:![j[@"parts"] count])throw std::runtime_error("A plant without a shape");
        for(NSDictionary *k in j[@"parts"]){
            const Batch b=batchFromJSON(k,mesh,pictures);
            if(b.texture<0)throw std::runtime_error("A plant without a picture");
            kind.parts.push_back({b.first,b.count,(int)b.texture,b.alphaTest>0});
        }
        if(j[@"afar"])kind.afar=integerField(j[@"afar"],0,(int32_t)pictures-1);
        kind.near=kind.crowd?0:length(j,@"near",1);kind.end=j[@"end"]?length(j,@"end",0):0;kind.half=length(j,@"half",1);kind.top=length(j,@"top",1);kind.foot=length(j,@"foot",-1e6f);
        course.plantKinds.push_back(std::move(kind));
    }
    course.plants=numbersFromFile<RallyPlants::Plant>(assetPath(folder,about[@"file"]));
    for(const auto &p:course.plants){
        for(float value:{p.x,p.y,p.z,p.scale,p.turn,p.light,p.warm,p.kind})if(!std::isfinite(value))throw std::runtime_error("Invalid plant");
        if(p.scale<=0 || p.scale>8 || p.kind<0 || p.kind!=std::floor(p.kind) || (size_t)p.kind>=course.plantKinds.size())throw std::runtime_error("Unknown plant");
        const auto &kind=course.plantKinds[(size_t)p.kind];
        if(kind.crowd && (p.turn<0 || p.turn>65535 || p.turn!=std::floor(p.turn)))throw std::runtime_error("Nobody of this number in a crowd");
        for(const auto &part:kind.parts)course.triangles+=part.count/3;
    }
}
// What stands higher than a man takes light from the ground around its foot, a little to the side of the sun. A man does it where he stands.
static std::vector<RallyGround::Shade> plantShades(const Course &course) {
    std::vector<RallyGround::Shade> shades;
    for(const auto &p:course.plants){
        const auto &kind=course.plantKinds[(size_t)p.kind];
        const float high=kind.top*p.scale,wide=kind.half*p.scale,aside=kind.crowd?0:high;
        if(kind.afar>=0 && high>300)shades.push_back({p.x-.22f*aside,p.y,p.z-.25f*aside,.92f*wide,std::min(.55f+high/5000,.95f)});
    }
    return shades;
}

// ---- the hall around the stadium (RallyHall.hpp)
static NSString *hallPicture(int look) {
    static NSString *const names[]={@"hall-boxes.jpg",@"hall-panels.jpg",@"hall-concrete.jpg",@"hall-lamps.jpg",@"hall-ribs.jpg",@"hall-band.jpg",@"hall-truss.png",@"hall-flood.png",@"hall-screen.jpg",@"hall-rail.png"};
    static_assert(std::size(names)==RallyHall::Looks-1,"Everything but the stands has a picture");
    return names[look-1];
}
// Its corners and triangles join those of the course.
static std::vector<Batch> joinHall(Mesh &mesh,NSUInteger pictures) {
    static_assert(sizeof(RallyHall::Corner)==sizeof(Vertex),"The hall has the same corners as a course");
    const RallyHall::Hall hall=RallyHall::build();
    const auto first=(uint32_t)mesh.vertices.size();
    for(const auto &c:hall.corners)mesh.vertices.push_back({c.x,c.y,c.z,c.u,c.v,c.r,c.g,c.b,c.a});
    std::vector<Batch> batches;
    for(int look=0;look<RallyHall::Looks;look++){
        Batch b;
        b.first=(uint32_t)mesh.indices.size();b.count=(uint32_t)hall.faces[(size_t)look].size();
        for(uint32_t n:hall.faces[(size_t)look])mesh.indices.push_back(first+n);
        b.tiled=true;b.stand=look==RallyHall::Stand;
        b.alphaTest=b.stand || look==RallyHall::Truss || look==RallyHall::Flood || look==RallyHall::Rail?.5f:0;
        if(!b.stand)b.texture=(NSInteger)pictures+look-1;
        batches.push_back(std::move(b));
    }
    return batches;
}

// How much of the sun comes through the crowns over a road, 0 to 1. Most courses say nothing about it.
static float sunThroughCrowns(NSNumber *number) {
    if(!number)return 0;
    const double much=[number isKindOfClass:NSNumber.class]?number.doubleValue:-1;
    if(much<0 || much>1)throw std::runtime_error("Invalid flecks of light");
    return (float)much;
}
static std::shared_ptr<Course> loadCourse(NSString *root,int track,id<MTLCommandQueue> queue,id<MTLLibrary> library) {
    const double began=nowSeconds();
    auto course=std::make_shared<Course>();
    course->track=track;
    id<MTLDevice> device=queue.device;
    MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:device];
    NSString *folder=[root stringByAppendingPathComponent:[NSString stringWithFormat:@"course-%d",track]];
    NSDictionary *about=jsonFile([folder stringByAppendingPathComponent:@"scene.json"]);
    if(integerField(about[@"course"][@"track"],0,99)!=track)throw std::runtime_error("Another course than expected");
    // A guest from another game says which of ours it resembles.
    const int like=track<=stadium?track:integerField(about[@"course"][@"like"],0,stadium);
    Mesh mesh=meshFromFolder(folder);
    NSArray *pictures=about[@"textures"];
    if(![pictures isKindOfClass:NSArray.class])throw std::runtime_error("A course without pictures");
    for(NSDictionary *j in about[@"batches"]){
        Batch b=batchFromJSON(j,mesh,pictures.count);
        b.land=[j[@"land"] isEqual:@YES];b.across=[j[@"across"] isEqual:@YES] && b.alphaTest>0 && b.texture>=0;b.edge=[j[@"edge"] isEqual:@YES] && b.alphaTest>0 && b.texture>=0;
        if(b.texture>=0){NSDictionary *picture=pictures[(NSUInteger)b.texture];b.tiled=[picture isKindOfClass:NSDictionary.class] && [picture[@"repeats"] isEqual:@YES];}
        b.placements=placementFrames(j[@"transform_frames"]);
        const auto [level,total]=levelShare(b,mesh);
        const bool ground=b.placements.empty() && level>.5*total;
        b.open=!ground && !b.land && !b.doubleSided && !b.blend && b.alphaTest==0 && b.placements.empty();
        b.groundDetail=ground && !b.land && (!b.alphaTest || b.edge) && b.texture>=0 && b.count>=24 && level>=8e6;
        course->triangles+=b.count/3;
        course->batches.push_back(std::move(b));
    }
    if(course->batches.empty())throw std::runtime_error("An empty course");
    readPlants(*course,about[@"plants"],folder,mesh,pictures.count);
    for(NSArray *point in about[@"line"])course->line.push_back(vector3(point));
    std::vector<RallyGround::Triangle> hills;
    course->terrain=loadTerrain(about[@"terrain"],folder,course->line,hills,queue,loader);
    if(course->terrain)for(const auto &patch:course->terrain->patches)course->triangles+=patch.count/3;
    if(NSArray *air=about[@"course"][@"air"]){                  // three colors, and after how many units a third of a view is left
        if(![air isKindOfClass:NSArray.class] || air.count!=4 || [air[3] floatValue]<1000)throw std::runtime_error("Invalid air");
        course->air=(float4){[air[0] floatValue],[air[1] floatValue],[air[2] floatValue],1/[air[3] floatValue]};
    }
    if(NSArray *sun=about[@"course"][@"sun"]){
        if(![sun isKindOfClass:NSArray.class] || sun.count!=4)throw std::runtime_error("Invalid sun");
        const float3 toward={[sun[0] floatValue],[sun[1] floatValue],[sun[2] floatValue]};const float gold=[sun[3] floatValue];
        if(!(simd_length(toward)>.5f) || !(gold>=0) || gold>1 || (gold>0 && std::any_of(course->batches.begin(),course->batches.end(),[](const Batch &b){return b.land;})))throw std::runtime_error("Invalid sun");
        const float3 unit=simd_normalize(toward);course->sun=(float4){unit.x,unit.y,unit.z,gold};
    }
    course->middle=(mesh.low+mesh.high)*.5f;course->reach=std::max(simd_length(mesh.high-mesh.low)*.5f,1.f);
    std::vector<Batch> hall;
    if(track==stadium)hall=joinHall(mesh,pictures.count);
    cutIntoPieces(course->batches,mesh);
    course->vertices=meshBuffer(mesh.vertices,device);course->indices=meshBuffer(mesh.indices,device);
    course->grains=rallyGrains(like,pictures,course->batches,loader);
    auto ground=rallyGroundMap(course->grains,course->batches,mesh.vertices.data(),mesh.indices.data(),course->line,plantShades(*course));
    auto solid=cameraGround(course->batches,mesh.vertices.data(),mesh.indices.data(),course->line,std::move(hills));
    auto layers=surfaceLayers(course->batches,mesh);

    // ---- pictures: those of the library, enlarged where there is a pack, and refined
    course->pictures=libraryPictures(pictures,folder,device,loader);
    std::map<NSInteger,PictureRequest> wanted;
    for(const auto &b:course->batches){
        auto want=[&](NSInteger number){
            if(number<0 || b.land)return;
            id<MTLTexture> base=course->pictures[(size_t)number];
            const PictureRole role=sceneryRole(like,pictures[(NSUInteger)number],b);
            if(role==PictureRole::None || std::max(base.width,base.height)<16 || std::min(base.width,base.height)<4)return;
            auto &request=wanted[number];
            if(!request.base){request.base=base;request.role=role;}
            request.grained|=b.grain>=0;
        };
        want(b.texture);for(NSInteger frame:b.frames)want(frame);
    }
    for(const auto &kind:course->plantKinds){
        auto want=[&](int number,bool cut){auto &request=wanted[number];request.base=course->pictures[(size_t)number];request.role=cut?PictureRole::Cutout:PictureRole::Surface;};
        for(const auto &part:kind.parts)want(part.picture,part.cut);
        if(kind.afar>=0)want(kind.afar,true);
    }
    std::vector<PictureRequest> requests;std::vector<id> originals;std::vector<NSInteger> places;
    for(const auto &[number,request]:wanted){requests.push_back(request);originals.push_back(pictures[(NSUInteger)number]);places.push_back(number);}
    findEnlarged(requests,originals,track,device);
    const auto fine=refinePictures(requests,like,queue,library,loader);
    for(size_t n=0;n<places.size();n++){course->pictures[(size_t)places[n]]=fine[n];course->enlarged+=requests[n].colors!=nil;}

    if(!hall.empty()){
        for(int look=1;look<RallyHall::Looks;look++){
            course->pictures.push_back(rallyArt(hallPicture(look),loader));
            if(!course->pictures.back())throw std::runtime_error("A picture of the hall is missing");
        }
        course->people=pictureStack(@[@"hall-people-1.png",@"hall-people-2.png"],1,RallyHall::rows,queue,loader);
        for(Batch &b:hall){course->triangles+=b.count/3;course->batches.push_back(std::move(b));}
    }

    // ---- what goes with it
    for(size_t n=0;n<skyCount;n++){
        if(n==skyOf(Conditions::Light::Rain) && !rally::has(track,rally::Light::Rain))continue;
        const SkyArt art=skyArt(like,n);
        if(NSString *own=ownSky(root,track,n)){
            NSDictionary *sky=about[@"course"][@"sky"];              // its horizon in thousandths of the height
            course->skies[n]={pictureFile(own,loader),integerField(sky[@"horizon"],1,999)/1000.f,(float)integerField(sky[@"turns"],1,8)};
        }else course->skies[n]={rallyArt(art.file,loader),art.horizon,art.turns};
        if(!course->skies[n].painting)throw std::runtime_error("The sky of a course is missing");
    }
    for(int night=0;night<2;night++){
        NSString *around=[root stringByAppendingPathComponent:[NSString stringWithFormat:@"environments/%d-%d",like,night]];
        NSDictionary *environment=jsonFile([around stringByAppendingPathComponent:@"model.json"]);
        NSUInteger ignored=0;
        const auto all=carPictures(environment[@"textures"],around,queue,loader,&ignored);
        for(NSInteger frame:framesFromJSON(environment[@"frames"],all.size()))course->surroundings[(size_t)night].push_back(all[(size_t)frame]);
        if(course->surroundings[(size_t)night].empty())throw std::runtime_error("A course without surroundings");
    }
    static const DustPictures dust=dustPictures(queue,loader);     // the same on all courses
    course->dust=dust;
    auto splinter=loadModel([root stringByAppendingPathComponent:[NSString stringWithFormat:@"effects/%d/aztri",like]],true,queue,loader);
    refineEffects(*splinter,like,queue,library,loader);
    course->effects["aztri"]=splinter;
    rallyShade(course->grains,ground.get(),sunThroughCrowns(about[@"course"][@"flecks"]),device);
    course->solid=solid.get();
    course->layers=meshBuffer(layers.get(),device);
    course->took=(nowSeconds()-began)*1000;
    return course;
}

// Courses and cars that are ready, and what is on its way. One thing after the
// other is loaded beside the pictures, most wanted first, and each of them uses
// all cores. Only the main thread asks.
class Shelf {
    struct Content {
        std::deque<std::shared_ptr<Course>> courses;            // the one used last at the end
        std::array<std::array<std::shared_ptr<Model>,5>,2> cars;
        bool busy=false;double again=0;std::string problem;
    };
    std::shared_ptr<Content> content=std::make_shared<Content>();
    template<class Make,class Keep> void load(Make make,Keep keep) {
        auto shelf=content;shelf->busy=true;
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{@autoreleasepool{
            std::string problem;decltype(make()) made;
            try{made=make();}catch(const std::exception &error){problem=error.what();}
            dispatch_async(dispatch_get_main_queue(),^{
                shelf->busy=false;
                if(made){keep(*shelf,made);shelf->problem.clear();return;}
                if(problem!=shelf->problem)fprintf(stderr,"Not loaded: %s\n",problem.c_str());
                shelf->problem=problem;shelf->again=nowSeconds()+1;
            });
        }});
    }
public:
    id<MTLCommandQueue> queue=nil;id<MTLLibrary> shaders=nil;
    std::string root;

    std::shared_ptr<const Course> course(int track) {
        auto &all=content->courses;
        const auto known=std::find_if(all.begin(),all.end(),[&](const auto &c){return c->track==track;});
        if(known==all.end())return nullptr;
        if(known!=std::prev(all.end())){auto found=*known;all.erase(known);all.push_back(found);}
        return all.back();
    }
    std::shared_ptr<const Model> car(int number,bool night)const {return number<0 || number>4?nullptr:content->cars[night][(size_t)number];}
    bool cars(bool night)const {return std::all_of(content->cars[night].begin(),content->cars[night].end(),[](const auto &car){return car!=nullptr;});}
    std::shared_ptr<const Course> last()const {return content->courses.empty()?nullptr:content->courses.back();}
    NSUInteger enlargedCars()const {NSUInteger n=0;for(const auto &light:content->cars)for(const auto &car:light)if(car)n+=car->enlarged;return n;}
    const std::string &problem()const {return content->problem;}

    // Load what is missing for this place. Everything by day comes along, because the menus show it.
    void want(int track,bool night) {
        if(content->busy || root.empty() || nowSeconds()<content->again)return;
        NSString *folder=@(root.c_str());
        id<MTLCommandQueue> with=queue;id<MTLLibrary> library=shaders;
        auto wantCar=[&](bool dark){
            for(int n=0;n<5;n++)if(!content->cars[dark][(size_t)n]){
                load([=]{
                    MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:with.device];
                    auto car=loadModel([folder stringByAppendingPathComponent:[NSString stringWithFormat:@"cars/%d-%d",n,dark]],false,with,loader);
                    refineEffects(*car,2,with,library,loader);
                    return car;
                },[=](Content &shelf,std::shared_ptr<Model> car){shelf.cars[dark][(size_t)n]=car;});
                return true;
            }
            return false;
        };
        // A car takes a moment, a course a second.
        if(night && wantCar(true))return;
        if(track>=0 && !course(track)){
            load([=]{return loadCourse(folder,track,with,library);},[](Content &shelf,std::shared_ptr<Course> course){
                shelf.courses.push_back(course);
                if(shelf.courses.size()>2)shelf.courses.pop_front();
            });
            return;
        }
        wantCar(false);
    }
};
