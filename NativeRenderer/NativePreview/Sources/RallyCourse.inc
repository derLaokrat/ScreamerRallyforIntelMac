// SPDX-License-Identifier: GPL-3.0-only
// A course with everything that belongs to it: road, houses and trees, the land
// around it, its sky by day and by night, what the cars reflect there, and the
// dust, shadows and marks in its colors. It is loaded once and then complete.

// ---- the sky: a painting that goes around the course a few times
struct Sky { id<MTLTexture> painting=nil;float horizon=.7f,turns=3; };
struct SkyArt { NSString *file;float horizon,turns; };      // the row of the horizon, as a share of the height
static SkyArt skyArt(int track,bool night) {
    static const SkyArt days[]={{@"sky-wales-day.jpg",.56f,3},{@"sky-sweden-day.jpg",.70f,3},{@"sky-china-day.jpg",.5926f,3},{@"sky-canada-day.jpg",.70f,3},
        {@"sky-italy-day.jpg",.69f,3},{@"sky-arizona-day.jpg",.625f,3},{@"sky-stadium.jpg",.93f,5}};
    static const SkyArt nights[]={{@"sky-wales-night.jpg",.56f,3},{@"sky-sweden-night.jpg",.70f,3},{@"sky-china-night.jpg",.5816f,3},{@"sky-canada-night.jpg",.70f,3},
        {@"sky-italy-night.jpg",.69f,3},{@"sky-arizona-night.jpg",.625f,3},{@"sky-stadium.jpg",.93f,5}};
    return (night?nights:days)[track];
}

struct Course {
    int track=-1;
    id<MTLBuffer> vertices=nil,indices=nil;
    std::vector<Batch> batches;
    std::vector<id<MTLTexture>> pictures;
    std::vector<RallyGrain> grains;
    std::array<Sky,2> skies;                                    // by day, by night
    std::array<std::vector<id<MTLTexture>>,2> surroundings;     // what paint and windows reflect: outdoors first, then lamps and tunnels
    std::map<std::string,std::shared_ptr<Model>> effects;
    std::vector<float3> line;                                   // along the road, once around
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

static std::shared_ptr<Course> loadCourse(NSString *root,int track,id<MTLCommandQueue> queue,id<MTLLibrary> library) {
    const double began=nowSeconds();
    auto course=std::make_shared<Course>();
    course->track=track;
    id<MTLDevice> device=queue.device;
    MTKTextureLoader *loader=[[MTKTextureLoader alloc] initWithDevice:device];
    NSString *folder=[root stringByAppendingPathComponent:[NSString stringWithFormat:@"course-%d",track]];
    NSDictionary *about=jsonFile([folder stringByAppendingPathComponent:@"scene.json"]);
    if(integerField(about[@"course"][@"track"],0,6)!=track)throw std::runtime_error("Another course than expected");
    const Mesh mesh=meshFromFolder(folder);
    NSArray *pictures=about[@"textures"];
    if(![pictures isKindOfClass:NSArray.class])throw std::runtime_error("A course without pictures");
    for(NSDictionary *j in about[@"batches"]){
        Batch b=batchFromJSON(j,mesh,pictures.count);
        b.land=[j[@"land"] isEqual:@YES];b.across=[j[@"across"] isEqual:@YES] && b.alphaTest>0 && b.texture>=0;
        b.placements=placementFrames(j[@"transform_frames"]);
        const auto [level,total]=levelShare(b,mesh);
        b.ground=b.placements.empty() && level>.5*total;
        b.open=!b.ground && !b.land && !b.doubleSided && !b.blend && b.alphaTest==0 && b.placements.empty();
        b.groundDetail=b.ground && !b.land && !b.alphaTest && b.texture>=0 && b.count>=24 && level>=8e6;
        course->triangles+=b.count/3;
        course->batches.push_back(std::move(b));
    }
    if(course->batches.empty())throw std::runtime_error("An empty course");
    for(NSArray *point in about[@"line"])course->line.push_back(vector3(point));
    course->middle=(mesh.low+mesh.high)*.5f;course->reach=std::max(simd_length(mesh.high-mesh.low)*.5f,1.f);
    course->vertices=meshBuffer(mesh.vertices,device);course->indices=meshBuffer(mesh.indices,device);
    course->grains=rallyGrains(track,pictures,course->batches,loader);
    auto ground=rallyGroundMap(course->grains,course->batches,mesh.vertices.data(),mesh.indices.data());

    // ---- pictures: those of the library, enlarged where there is a pack, and refined
    course->pictures=libraryPictures(pictures,folder,device,loader);
    std::map<NSInteger,PictureRequest> wanted;
    for(const auto &b:course->batches){
        auto want=[&](NSInteger number){
            if(number<0 || b.land)return;
            id<MTLTexture> base=course->pictures[(size_t)number];
            const PictureRole role=sceneryRole(track,pictures[(NSUInteger)number],b);
            if(role==PictureRole::None || std::max(base.width,base.height)<16 || std::min(base.width,base.height)<4)return;
            auto &request=wanted[number];
            if(!request.base){request.base=base;request.role=role;}
            request.grained|=b.grain>=0;
        };
        want(b.texture);for(NSInteger frame:b.frames)want(frame);
    }
    std::vector<PictureRequest> requests;std::vector<id> originals;std::vector<NSInteger> places;
    for(const auto &[number,request]:wanted){requests.push_back(request);originals.push_back(pictures[(NSUInteger)number]);places.push_back(number);}
    findEnlarged(requests,originals,device);
    const auto fine=refinePictures(requests,track,queue,library,loader);
    for(size_t n=0;n<places.size();n++){course->pictures[(size_t)places[n]]=fine[n];course->enlarged+=requests[n].colors!=nil;}

    // ---- what goes with it
    for(int night=0;night<2;night++){
        const SkyArt art=skyArt(track,night);
        course->skies[(size_t)night]={rallyArt(art.file,loader),art.horizon,art.turns};
        if(!course->skies[(size_t)night].painting)throw std::runtime_error("The sky of a course is missing");
        NSString *around=[root stringByAppendingPathComponent:[NSString stringWithFormat:@"environments/%d-%d",track,night]];
        NSDictionary *environment=jsonFile([around stringByAppendingPathComponent:@"model.json"]);
        NSUInteger ignored=0;
        const auto all=carPictures(environment[@"textures"],around,queue,loader,&ignored);
        for(NSInteger frame:framesFromJSON(environment[@"frames"],all.size()))course->surroundings[(size_t)night].push_back(all[(size_t)frame]);
        if(course->surroundings[(size_t)night].empty())throw std::runtime_error("A course without surroundings");
    }
    static NSDictionary<NSString *,NSString *> *effects=@{@"asmoke":@"smoke",@"a2smoke":@"smoke",@"aztri":@"mark",@"az1tri":@"mark",@"ashadow":@"shadow"};
    for(NSString *name in effects){
        auto model=loadModel([root stringByAppendingPathComponent:[NSString stringWithFormat:@"effects/%d/%@",track,name]],effects[name],queue,loader);
        refineEffects(*model,track,queue,library,loader);
        course->effects[name.UTF8String]=model;
    }
    rallyShade(course->grains,ground.get(),device);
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
                    auto car=loadModel([folder stringByAppendingPathComponent:[NSString stringWithFormat:@"cars/%d-%d",n,dark]],nil,with,loader);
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
