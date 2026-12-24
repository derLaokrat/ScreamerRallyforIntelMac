// SPDX-License-Identifier: GPL-3.0-only
// The five cars, and what moves around them in a race: dust, shadows and marks.
// A model is loaded once. A race only says where its cars are.

struct Model {
    id<MTLBuffer> vertices=nil,indices=nil,normals=nil;
    std::vector<Batch> batches;
    std::vector<id<MTLTexture>> pictures;
    std::vector<Part> places;                   // its parts, standing still
    std::vector<size_t> glass;                  // windows, for the reflections of a course
    uint64_t triangles=0;
    NSUInteger enlarged=0;
};

static bool runningGear(const std::string &name) {
    static const std::set<std::string> names={"fai","fli","fri","rli","rri","flx","frx","blx","brx"};
    return names.count(name)>0;
}

// Original pictures say with their see-through parts what a surface looks like
// from the side. Nothing is lost to their opacity: it is there or it is not.
static RallyShape::Image originalPicture(NSDictionary *about,NSString *folder) {
    RallyShape::Image image;
    const NSUInteger w=[about[@"width"] unsignedIntegerValue],h=[about[@"height"] unsignedIntegerValue];
    if(!w || !h || w>1024 || h>1024)return image;
    NSData *data=[NSData dataWithContentsOfFile:assetPath(folder,about[@"path"])];
    CGImageRef picture=data.length?[NSBitmapImageRep imageRepWithData:data].CGImage:nil;
    if(!picture || CGImageGetWidth(picture)!=w || CGImageGetHeight(picture)!=h)return image;
    std::vector<uint8_t> pixels(w*h*4);
    CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
    CGContextRef context=CGBitmapContextCreate(pixels.data(),w,h,8,w*4,space,(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if(!context)return image;
    CGContextDrawImage(context,CGRectMake(0,0,w,h),picture);
    CGContextRelease(context);
    image.width=(int)w;image.height=(int)h;image.rgba=std::move(pixels);
    return image;
}

// RallyShape.hpp gives a car its rounder shape. Batches keep their place in the
// list, and new pieces follow at its end.
static bool reshapeCar(std::vector<Batch> &batches,Mesh &mesh,const std::vector<std::string> &names,const std::vector<Part> &places,
                       NSArray *pictures,NSString *folder) {
    static_assert(sizeof(RallyShape::Point)==sizeof(Vertex),"Both describe the same vertex");
    std::vector<RallyShape::Part> parts;
    for(const auto &place:places)parts.push_back({names.at((size_t)place.slot),{place.position.x,place.position.y,place.position.z}});
    RallyShape::Mesh shape;
    shape.points.resize(mesh.vertices.size());
    memcpy(shape.points.data(),mesh.vertices.data(),mesh.vertices.size()*sizeof(Vertex));
    shape.normals=mesh.normals;shape.indices=mesh.indices;
    std::vector<RallyShape::Batch> pieces;std::vector<size_t> origin;
    std::vector<RallyShape::Image> images;std::map<NSInteger,int> known;
    for(size_t n=0;n<batches.size();n++){
        const Batch &b=batches[n];
        const auto part=std::find_if(places.begin(),places.end(),[&](const Part &p){return p.slot==b.part;});
        if(part==places.end())return false;
        RallyShape::Batch piece;
        piece.first=b.first;piece.count=b.count;piece.part=(int)(part-places.begin());
        piece.cutout=b.alphaTest>0;piece.reflection=b.reflects;piece.doubleSided=b.doubleSided;
        piece.glass=b.reflects || b.blend || b.glass>=0;
        if(b.texture>=0 && piece.cutout){
            auto image=known.find(b.texture);
            if(image==known.end()){
                auto picture=originalPicture(pictures[(NSUInteger)b.texture],folder);
                image=known.emplace(b.texture,picture.width?(int)images.size():-1).first;
                if(picture.width)images.push_back(std::move(picture));
            }
            piece.image=image->second;piece.cutout=piece.image>=0;
        }else if(b.texture>=0)piece.image=-2;       // it has a picture, but which one does not matter
        pieces.push_back(piece);origin.push_back(n);
    }
    if(!RallyShape::reshape(shape,pieces,parts,images))return false;
    mesh.vertices.resize(shape.points.size());
    memcpy(mesh.vertices.data(),shape.points.data(),shape.points.size()*sizeof(Vertex));
    mesh.normals=std::move(shape.normals);mesh.indices=std::move(shape.indices);
    for(size_t n=0;n<pieces.size();n++){
        const auto &piece=pieces[n];
        if(!piece.changed)continue;
        if(n>=origin.size()){origin.push_back(batches.size());batches.push_back(batches[origin[(size_t)piece.source]]);}
        Batch &b=batches[origin[n]];
        b.first=piece.first;b.count=piece.count;b.doubleSided=piece.doubleSided;
        b.part=places[(size_t)piece.part].slot;b.gear=runningGear(names[(size_t)b.part]);
        float3 low={INFINITY,INFINITY,INFINITY},high=-low;
        for(size_t i=b.first;i<(size_t)b.first+b.count;i++){
            const auto &v=mesh.vertices.at(mesh.indices.at(i));const float3 at={v.x,v.y,v.z};
            low=simd_min(low,at);high=simd_max(high,at);
        }
        b.center=(low+high)*.5f;
    }
    return true;
}

// The original has two layers for a window: one with the surroundings, and its
// tint above. Their triangles differ, which flickers. So the tint gets both.
static void joinGlass(std::vector<Batch> &batches,Mesh &mesh) {
    using Point=std::tuple<float,float,float>;
    auto point=[&](uint32_t i){const auto &v=mesh.vertices[i];return Point{v.x,v.y,v.z};};
    auto normal=[&](uint32_t i){const float *n=&mesh.normals[(size_t)i*3];return (float3){n[0],n[1],n[2]};};
    for(size_t i=0;i<batches.size();i++){
        Batch &around=batches[i];
        if(!around.reflects)continue;
        std::map<Point,std::vector<float3>> samples;
        for(size_t j=around.first;j<(size_t)around.first+around.count;j++)samples[point(mesh.indices[j])].push_back(normal(mesh.indices[j]));
        std::vector<Batch *> panes;std::map<uint32_t,float3> mapped;std::set<Point> covered;
        for(auto &b:batches){
            // The window of a hatch belongs to the second part of the body, at the same place.
            const bool hatch=around.part==0 && b.part==1;
            if((b.part!=around.part && !hatch) || b.blendMode!=BlendMode::Alpha || b.texture<0)continue;
            const auto first=mesh.indices.begin()+b.first,last=first+b.count;
            if(hatch && !std::all_of(first,last,[&](uint32_t v){return samples.count(point(v))>0;}))continue;
            // A pillar can touch another pane that looks elsewhere. The normal
            // closest to the mean of this pane is the right one.
            float3 axis={0,0,0};
            for(auto v=first;v!=last;++v)if(const auto it=samples.find(point(*v));it!=samples.end())for(auto n:it->second)axis+=n;
            if(simd_length_squared(axis)<.01f)continue;
            panes.push_back(&b);
            for(auto v=first;v!=last;++v){
                const auto it=samples.find(point(*v));
                float3 best=simd_normalize(axis);
                if(it!=samples.end()){
                    covered.insert(it->first);
                    best=*std::max_element(it->second.begin(),it->second.end(),[&](float3 a,float3 c){return simd_dot(a,axis)<simd_dot(c,axis);});
                }
                mapped[*v]=simd_length_squared(best)>.01f?best:simd_normalize(axis);
            }
        }
        if(covered.size()!=samples.size() || panes.empty())continue;
        for(const auto &[vertex,n]:mapped)for(int d=0;d<3;d++)mesh.normals[(size_t)vertex*3+(size_t)d]=n[d];
        for(auto *b:panes){b->glass=(int)i;b->blend=false;b->blendMode=BlendMode::Opaque;}
        around.combinedGlass=true;
    }
    // Where that was not possible, the tint lies just in front of its reflection.
    const bool layers=std::any_of(batches.begin(),batches.end(),[](const Batch &b){return b.reflects && !b.combinedGlass;});
    if(layers)for(auto &b:batches)if(b.blendMode==BlendMode::Alpha){b.layerBias=.5f;b.overReflection=true;}
}

// The barrel of a tire is a part of its own, apart from the wheel that turns.
static void pairTires(std::vector<Batch> &batches,const std::vector<std::string> &names) {
    static const std::map<std::string,std::string> pairs={{"fli","flx"},{"fri","frx"},{"rli","blx"},{"rri","brx"}};
    for(auto &b:batches){
        const auto pair=pairs.find(names[(size_t)b.part]);
        if(b.texture>=0 || b.blend || pair==pairs.end())continue;
        const auto face=std::find(names.begin(),names.end(),pair->second);
        // It begins at the axle and goes outward.
        const float width=std::fabs(b.center.x)*2.f;
        if(face!=names.end() && width>=20 && width<=160){b.treadFace=(int)(face-names.begin());b.treadWidth=width;}
    }
}
// Only the turn about the axle counts, neither steering nor the springs.
static float2 treadPhase(float4x4 tire,float4x4 face) {
    const float2 phase={simd_dot(tire.columns[1].xyz,face.columns[1].xyz),simd_dot(tire.columns[2].xyz,face.columns[1].xyz)};
    return simd_length_squared(phase)>.0001f?simd_normalize(phase):(float2){1,0};
}

// The private pack has the pictures of the cars eight times as large, as plain
// numbers. There are few of them, so each stays once it is loaded.
static std::vector<id<MTLTexture>> carPictures(NSArray *items,NSString *folder,id<MTLCommandQueue> queue,MTKTextureLoader *loader,NSUInteger *enlarged) {
    auto pictures=libraryPictures(items,folder,queue.device,loader);
    static std::mutex guard;
    static NSMutableDictionary<NSString *,id<MTLTexture>> *known=[NSMutableDictionary dictionary];
    NSString *pack=[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"RallyCarsHD"];
    std::vector<NSString *> names(pictures.size());
    __strong NSString **digests=names.data();
    __strong id<MTLTexture> *originals=pictures.data();
    for(size_t n=0;n<pictures.size();n++)digests[n]=[NSString stringWithFormat:@"%llu/%@",queue.device.registryID,pictureDigest(items[n])];
    auto large=picturesOf(pictures.size(),^id<MTLTexture>(size_t n){
        NSString *digest=pictureDigest(items[n]);
        {
            std::lock_guard<std::mutex> lock(guard);
            if(known[digests[n]])return known[digests[n]];
        }
        const NSUInteger w=originals[n].width*8,h=originals[n].height*8;
        NSData *data=digest?[NSData dataWithContentsOfFile:[pack stringByAppendingPathComponent:[digest stringByAppendingPathExtension:@"rgba"]] options:NSDataReadingMappedIfSafe error:nil]:nil;
        return data?plainPicture(data,w,h,true,queue.device):nil;
    });
    id<MTLCommandBuffer> command=[queue commandBuffer];
    id<MTLBlitCommandEncoder> blit=[command blitCommandEncoder];
    std::lock_guard<std::mutex> lock(guard);
    for(size_t n=0;n<pictures.size();n++){
        if(!large[n])continue;
        if(!known[names[n]]){[blit generateMipmapsForTexture:large[n]];known[names[n]]=large[n];}
        pictures[n]=known[names[n]];(*enlarged)++;
    }
    [blit endEncoding];[command commit];[command waitUntilCompleted];
    if(command.status!=MTLCommandBufferStatusCompleted)throw std::runtime_error("The pictures of a car could not be prepared");
    return pictures;
}

// Smoke is a cloud around its wheel, although the original drew it flat. Its
// front decides what hides it, while the picture stays where it is.
static float particleDepthBias(BlendMode mode,float3 extent) {
    return mode==BlendMode::Alpha?std::clamp(std::max(extent.x,extent.y),0.f,600.f):0;
}
// Small splinters fly just above the road, shadows and tire marks lie on it.
static float decalDepthBias(NSString *effect,BlendMode mode,float3 extent) {
    return [effect isEqual:@"mark"] && mode==BlendMode::Opaque && simd_reduce_max(extent)<=32?384.f:16.f;
}

static std::shared_ptr<Model> finishModel(std::vector<Batch> batches,const Mesh &mesh,id<MTLDevice> device) {
    auto model=std::make_shared<Model>();
    model->vertices=meshBuffer(mesh.vertices,device);model->indices=meshBuffer(mesh.indices,device);model->normals=meshBuffer(mesh.normals,device);
    for(const auto &b:batches)model->triangles+=b.count/3;
    model->batches=std::move(batches);
    return model;
}

// effect: smoke, mark or shadow. A car has none.
static std::shared_ptr<Model> loadModel(NSString *folder,NSString *effect,id<MTLCommandQueue> queue,MTKTextureLoader *loader) {
    NSDictionary *about=jsonFile([folder stringByAppendingPathComponent:@"model.json"]);
    Mesh mesh=meshFromFolder(folder);
    NSArray *pictures=about[@"textures"];
    std::vector<std::string> names;std::vector<Part> places;
    for(id name in about[@"part_names"])names.push_back([name isKindOfClass:NSString.class]?[name UTF8String]:"");
    for(NSDictionary *place in about[@"places"])places.push_back(partFromJSON(place));
    if(names.empty() || names.size()>13 || mesh.normals.empty())throw std::runtime_error("Incomplete model");
    std::vector<Batch> batches;
    for(NSDictionary *j in about[@"batches"]){
        Batch b=batchFromJSON(j,mesh,pictures.count);
        b.part=integerField(j[@"part_slot"],0,(int32_t)names.size()-1);
        b.reflects=[j[@"texgen"] isEqual:@"original-reflection"];
        b.gear=runningGear(names[(size_t)b.part]);
        batches.push_back(std::move(b));
    }
    NSUInteger enlarged=0;
    if(effect){
        for(auto &b:batches){
            float3 low={INFINITY,INFINITY,INFINITY},high=-low;
            for(size_t n=b.first;n<(size_t)b.first+b.count;n++){const auto &v=mesh.vertices[mesh.indices[n]];low=simd_min(low,(float3){v.x,v.y,v.z});high=simd_max(high,(float3){v.x,v.y,v.z});}
            b.doubleSided=true;
            if([effect isEqual:@"smoke"])b.layerBias=particleDepthBias(b.blendMode,high-low);
            else b.decalBias=decalDepthBias(effect,b.blendMode,high-low);
            b.effect=[effect isEqual:@"smoke"] && b.blendMode==BlendMode::Alpha?PictureRole::Dust:
                     [effect isEqual:@"shadow"] && b.blendMode==BlendMode::Alpha?PictureRole::Shadow:
                     [effect isEqual:@"mark"] && b.blendMode==BlendMode::Opaque?PictureRole::Rubber:PictureRole::None;
        }
    }else{
        joinGlass(batches,mesh);
        reshapeCar(batches,mesh,names,places,pictures,folder);
        pairTires(batches,names);
        for(auto &b:batches)if(b.blendMode==BlendMode::Modulate2x)b.effect=PictureRole::Beam;     // of the headlights
    }
    auto model=finishModel(std::move(batches),mesh,queue.device);
    model->pictures=effect?libraryPictures(pictures,folder,queue.device,loader):carPictures(pictures,folder,queue,loader,&enlarged);
    model->places=std::move(places);model->enlarged=enlarged;
    for(size_t n=0;n<model->batches.size();n++)if(model->batches[n].glass>=0)model->glass.push_back(n);
    return model;
}

// Dust, shadows, tire marks and beams of light. role says which batches these are.
static void refineEffects(Model &model,int track,id<MTLCommandQueue> queue,id<MTLLibrary> library,MTKTextureLoader *loader) {
    std::map<NSInteger,PictureRole> roles;
    for(const auto &b:model.batches){
        if(b.effect==PictureRole::None || b.texture<0)continue;
        roles.emplace(b.texture,b.effect);
        for(NSInteger frame:b.frames)roles.emplace(frame,b.effect);
    }
    std::vector<PictureRequest> requests;std::vector<NSInteger> places;
    for(const auto &[number,role]:roles){requests.push_back({model.pictures[(size_t)number],role});places.push_back(number);}
    const auto fine=refinePictures(requests,track,queue,library,loader);
    for(size_t n=0;n<places.size();n++)model.pictures[(size_t)places[n]]=fine[n];
}

// ---- the turntable of the menus: a dial like the one of the instruments, and
// the shadow of the car, which turns with it. Flat layers in this order.
struct Turntable { std::shared_ptr<Model> dial,shadow; };
static Turntable turntable(id<MTLDevice> device) {
    constexpr float radius=900,pi=(float)M_PI;
    Mesh mesh;std::vector<Batch> batches;
    auto layer=[&](float4 color,const std::vector<std::array<float2,4>> &quads){
        Batch b;b.first=(uint32_t)mesh.indices.size();
        for(const auto &quad:quads){
            const uint32_t start=(uint32_t)mesh.vertices.size();
            for(int n=0;n<4;n++){
                mesh.vertices.push_back({quad[(size_t)n].x,2,quad[(size_t)n].y,n==1||n==2?1.f:0.f,n>1?1.f:0.f,color.x,color.y,color.z,color.w});
                mesh.normals.insert(mesh.normals.end(),{0,1,0});
            }
            mesh.indices.insert(mesh.indices.end(),{start,start+1,start+2,start,start+2,start+3});
        }
        b.count=(uint32_t)mesh.indices.size()-b.first;b.blend=true;b.blendMode=BlendMode::Alpha;b.doubleSided=true;b.decalBias=16;b.part=0;
        batches.push_back(b);
    };
    auto ring=[&](float inner,float outer,float from,float to,int parts){
        std::vector<std::array<float2,4>> quads;
        auto at=[&](int n,float r){const float a=from+(to-from)*n/parts;return (float2){r*cosf(a),r*sinf(a)};};
        for(int n=0;n<parts;n++)quads.push_back({at(n,inner),at(n,outer),at(n+1,outer),at(n+1,inner)});
        return quads;
    };
    auto ticks=[&](bool red){
        std::vector<std::array<float2,4>> quads;
        for(int n=0;n<36;n++)if((n>=3 && n<=6)==red){
            const float a=n*2*pi/36;
            const auto tick=ring(radius-(n%3?66:88),radius-42,a-.005f,a+.005f,1);
            quads.insert(quads.end(),tick.begin(),tick.end());
        }
        return quads;
    };
    layer((float4){14/255.f,17/255.f,22/255.f,.58f},ring(0,radius,0,2*pi,96));
    layer((float4){1,1,1,.36f},ring(radius-32,radius-26,0,2*pi,96));
    layer((float4){1,1,1,.46f},ticks(false));
    layer((float4){1,74/255.f,36/255.f,.95f},ticks(true));
    Turntable table;
    table.dial=finishModel(batches,mesh,device);
    mesh=Mesh();batches.clear();
    layer((float4){1,1,1,1},{{(float2){-430,-820},(float2){430,-820},(float2){430,820},(float2){-430,820}}});
    batches[0].texture=0;
    table.shadow=finishModel(batches,mesh,device);
    constexpr int size=128;
    NSMutableData *shade=[NSMutableData dataWithLength:size*size*4];
    auto *pixels=(uint8_t *)shade.mutableBytes;
    for(int y=0;y<size;y++)for(int x=0;x<size;x++){
        const float across=fabsf((x+.5f)/size*2-1)*430,along=fabsf((y+.5f)/size*2-1)*820;
        const float outside=hypotf(std::max(across-150,0.f)/250,std::max(along-500,0.f)/290);
        pixels[(y*size+x)*4+3]=(uint8_t)lroundf(215*powf(std::max(0.f,1-outside),1.7f));
    }
    table.shadow->pictures.push_back(plainPicture(shade,size,size,false,device));
    table.dial->places=table.shadow->places={{0,{0,0,0},simd_quaternion(0.f,(float3){0,1,0})}};
    return table;
}
