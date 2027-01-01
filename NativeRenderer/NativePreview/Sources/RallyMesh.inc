// SPDX-License-Identifier: GPL-3.0-only
// What courses and cars have in common: triangles, what they are made of, and
// pictures. Everything comes from the library (Importer/library.py).

struct Vertex { float x,y,z,u,v,r,g,b,a; };
static_assert(sizeof(Vertex)==36,"A vertex of the library has 36 bytes");

enum class BlendMode { Opaque, Alpha, Modulate2x, SourceColor, Additive, Multiply };

// Triangles that are drawn together.
enum class Wheel : uint8_t { None,Rim,Tire };        // a rim with the side of its tire, and the tread around both
// Some triangles of a course that lie beside each other, and a ball around them.
struct Piece { uint32_t first=0,count=0;float3 middle={0,0,0};float reach=0; };
struct Batch {
    uint32_t first=0,count=0;
    NSInteger texture=-1;                       // the number of its picture, or none
    std::vector<NSInteger> frames;              // pictures that take turns
    int32_t animation=-1;                       // and what decides which
    float alphaTest=0;                          // above zero: a cut-out
    bool blend=false;BlendMode blendMode=BlendMode::Opaque;
    bool doubleSided=false;
    float3 center={0,0,0};
    // ---- of a course
    bool land=false;                            // beyond the verges
    bool edge=false;                            // a road that ends in the ground beside it, with bays and crumbs
    bool across=false;                          // a cut-out with another one across it, like the two pictures of a tree
    bool open=false;                            // walls, roofs and rocks, which have no back
    bool groundDetail=false;                    // a road or a meadow
    int grain=-1;                               // RallySurfaces.inc
    bool tiled=false;                           // repeats its picture, like a long road or a wall of the hall
    bool stand=false;                           // the people in it
    std::vector<float4x4> placements;           // of something that moves by itself
    std::vector<Piece> pieces;                  // in this order. Only those in sight are drawn. Without any, all of it is
    // ---- of a car, or of something around it
    int part=-1;                                // the place of its part among those of the car
    bool gear=false;                            // wheels and what carries them, which Rally painted before the body
    bool reflects=false;                        // shows the surroundings
    bool overReflection=false;                  // the paint of a window that has a reflection of its own
    bool combinedGlass=false;                   // the windows draw this one along
    int glass=-1;                               // the batch with the reflection of this window
    Wheel wheel=Wheel::None;float2 axle={0,0};float width=0;        // where the axle is in the picture of a rim, and how wide a tire is
    float decalBias=0,layerBias=0;              // lies on the ground, or in front of what it touches
    PictureRole effect=PictureRole::None;
};

// Intel and AMD cards cannot share textures with the processor. Metal keeps
// both copies of a managed one current.
static bool sharesMemory(id<MTLDevice> device) {return [device supportsFamily:MTLGPUFamilyApple1];}
static MTLStorageMode uploadStorage(id<MTLDevice> device) {return sharesMemory(device)?MTLStorageModeShared:MTLStorageModeManaged;}
static MTLResourceOptions meshStorage(id<MTLDevice> device) {return sharesMemory(device)?MTLResourceStorageModeShared:MTLResourceStorageModeManaged;}

static NSDictionary *jsonFile(NSString *path) {
    NSDictionary *attributes=[NSFileManager.defaultManager attributesOfItemAtPath:path error:nil];
    if(!attributes || attributes.fileSize>64*1024*1024)throw std::runtime_error("Missing or oversized file");
    NSError *error=nil;NSData *data=[NSData dataWithContentsOfFile:path options:0 error:&error];
    id value=data?[NSJSONSerialization JSONObjectWithData:data options:0 error:&error]:nil;
    if(![value isKindOfClass:NSDictionary.class])throw std::runtime_error([[NSString stringWithFormat:@"Cannot read %@: %@",path.lastPathComponent,error.localizedDescription] UTF8String]);
    return value;
}
static NSString *assetPath(NSString *folder,NSString *relative) {
    if(![relative isKindOfClass:NSString.class] || relative.isAbsolutePath || [relative.pathComponents containsObject:@".."])
        throw std::runtime_error("The library names its files relative to a folder");
    return [folder stringByAppendingPathComponent:relative];
}

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<float> normals;                 // three for each vertex, or none at all
    std::vector<uint32_t> indices;
    float3 low,high;
};
// Divides the surfaces of a course, so that one need not draw all of them at once: again and
// again in the middle of their longer side. In a piece the triangles keep their order.
static void cutIntoPieces(std::vector<Batch> &batches,Mesh &mesh) {
    constexpr size_t most=640;
    std::vector<uint32_t> order,sorted;std::vector<float3> middle;std::vector<std::pair<size_t,size_t>> open;
    auto place=[&](uint32_t n){const auto &v=mesh.vertices[n];return (float3){v.x,v.y,v.z};};
    for(Batch &b:batches){
        const size_t count=b.count/3;
        b.pieces.clear();
        if(!count || !b.placements.empty())continue;
        uint32_t *corners=mesh.indices.data()+b.first;
        middle.resize(count);order.resize(count);sorted.clear();sorted.reserve(3*count);
        for(size_t n=0;n<count;n++){
            middle[n]=(place(corners[3*n])+place(corners[3*n+1])+place(corners[3*n+2]))/3;order[n]=(uint32_t)n;
        }
        open.assign(1,{0,count});
        while(!open.empty()){
            const auto [from,to]=open.back();open.pop_back();
            const auto start=order.begin()+(std::ptrdiff_t)from,end=order.begin()+(std::ptrdiff_t)to;
            if(to-from>most){
                float3 low=middle[*start],high=low;
                for(auto n=start;n!=end;++n){low=simd_min(low,middle[*n]);high=simd_max(high,middle[*n]);}
                const float3 size=high-low;const int axis=size.x>=size.z?(size.x>=size.y?0:1):(size.z>=size.y?2:1);
                const size_t half=from+(to-from)/2;
                std::nth_element(start,order.begin()+(std::ptrdiff_t)half,end,[&](uint32_t a,uint32_t c){return middle[a][axis]<middle[c][axis];});
                open.push_back({half,to});open.push_back({from,half});
                continue;
            }
            std::sort(start,end);
            Piece piece;piece.first=b.first+(uint32_t)sorted.size();piece.count=(uint32_t)(3*(to-from));
            float3 low=place(corners[3**start]),high=low;
            for(auto n=start;n!=end;++n)for(size_t c=0;c<3;c++){
                const uint32_t corner=corners[3**n+c];
                sorted.push_back(corner);low=simd_min(low,place(corner));high=simd_max(high,place(corner));
            }
            piece.middle=(low+high)/2;piece.reach=simd_length(high-low)/2+1;
            b.pieces.push_back(piece);
        }
        std::copy(sorted.begin(),sorted.end(),corners);
    }
}
template<class T> static std::vector<T> numbersFromFile(NSString *path) {
    NSData *data=[NSData dataWithContentsOfFile:path options:0 error:nil];
    if(!data.length || data.length%sizeof(T) || data.length>256*1024*1024)throw std::runtime_error("Incomplete mesh");
    std::vector<T> numbers(data.length/sizeof(T));
    memcpy(numbers.data(),data.bytes,data.length);
    return numbers;
}
static Mesh meshFromFolder(NSString *folder) {
    Mesh mesh;
    mesh.vertices=numbersFromFile<Vertex>(assetPath(folder,@"vertices.bin"));
    mesh.indices=numbersFromFile<uint32_t>(assetPath(folder,@"indices.bin"));
    NSString *normals=assetPath(folder,@"normals.bin");
    if([NSFileManager.defaultManager fileExistsAtPath:normals]){
        mesh.normals=numbersFromFile<float>(normals);
        if(mesh.normals.size()!=mesh.vertices.size()*3)throw std::runtime_error("Not every corner has a normal");
        for(float value:mesh.normals)if(!std::isfinite(value) || fabsf(value)>8)throw std::runtime_error("Invalid normal");
    }
    if(mesh.vertices.size()>UINT32_MAX/2 || mesh.indices.size()%3)throw std::runtime_error("Invalid mesh");
    mesh.low=(float3){INFINITY,INFINITY,INFINITY};mesh.high=-mesh.low;
    for(const auto &v:mesh.vertices){
        const float3 at={v.x,v.y,v.z};
        if(!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.z))throw std::runtime_error("Invalid corner");
        mesh.low=simd_min(mesh.low,at);mesh.high=simd_max(mesh.high,at);
    }
    for(uint32_t index:mesh.indices)if(index>=mesh.vertices.size())throw std::runtime_error("A triangle without a corner");
    return mesh;
}
template<class T> static id<MTLBuffer> meshBuffer(const std::vector<T> &numbers,id<MTLDevice> device) {
    if(numbers.empty())return nil;
    id<MTLBuffer> buffer=[device newBufferWithBytes:numbers.data() length:numbers.size()*sizeof(T) options:meshStorage(device)];
    if(!buffer)throw std::runtime_error("No memory left for a mesh");
    return buffer;
}

static BlendMode blendModeFromJSON(NSDictionary *batch) {
    if(![batch[@"blend"] isEqual:@YES])return BlendMode::Opaque;
    static NSDictionary<NSString *,NSNumber *> *modes=@{@"alpha":@((int)BlendMode::Alpha),@"modulate2x":@((int)BlendMode::Modulate2x),
        @"source_color":@((int)BlendMode::SourceColor),@"additive":@((int)BlendMode::Additive),@"multiply":@((int)BlendMode::Multiply)};
    NSNumber *mode=[batch[@"blend_mode"] isKindOfClass:NSString.class]?modes[batch[@"blend_mode"]]:nil;
    if(!mode)throw std::runtime_error("Unknown way to mix colors");
    return (BlendMode)mode.intValue;
}
static std::vector<NSInteger> framesFromJSON(NSArray *values,NSUInteger count) {
    std::vector<NSInteger> frames;
    if(!values)return frames;
    if(![values isKindOfClass:NSArray.class] || !values.count || values.count>1024 || !count)throw std::runtime_error("Invalid moving picture");
    for(id value in values)frames.push_back(integerField(value,0,(int32_t)count-1));
    return frames;
}
// The part of a batch that courses and cars share.
static Batch batchFromJSON(NSDictionary *j,const Mesh &mesh,NSUInteger pictures) {
    if(![j isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid surface");
    Batch b;
    b.first=(uint32_t)integerField(j[@"first_index"],0);b.count=(uint32_t)integerField(j[@"index_count"],3);
    if(b.count%3 || b.first>mesh.indices.size() || b.count>mesh.indices.size()-b.first)throw std::runtime_error("A surface without triangles");
    if([j[@"texture"] isKindOfClass:NSNumber.class])b.texture=integerField(j[@"texture"],0,(int32_t)pictures-1);
    b.frames=framesFromJSON(j[@"animation_textures"],pictures);
    if([j[@"animation"] isKindOfClass:NSNumber.class])b.animation=integerField(j[@"animation"]);
    b.alphaTest=[j[@"alpha_test"] isEqual:@YES]?.5f:0;
    b.blendMode=blendModeFromJSON(j);b.blend=b.blendMode!=BlendMode::Opaque;
    b.doubleSided=[j[@"double_sided"] isEqual:@YES];
    float3 low={INFINITY,INFINITY,INFINITY},high=-low;
    for(size_t n=b.first;n<(size_t)b.first+b.count;n++){
        const auto &v=mesh.vertices[mesh.indices[n]];const float3 at={v.x,v.y,v.z};
        low=simd_min(low,at);high=simd_max(high,at);
    }
    b.center=(low+high)*.5f;
    return b;
}

// ---- pictures --------------------------------------------------------------
// Some have a mask that has to stay apart from their colors. Image files
// multiply the two, so those pictures come as plain numbers.
static id<MTLTexture> plainPicture(NSData *rgba,NSUInteger width,NSUInteger height,bool levels,id<MTLDevice> device) {
    if(!width || !height || width>4096 || height>4096 || rgba.length!=width*height*4)return nil;
    auto d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:width height:height mipmapped:levels];
    d.storageMode=uploadStorage(device);
    id<MTLTexture> texture=[device newTextureWithDescriptor:d];
    [texture replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0 withBytes:rgba.bytes bytesPerRow:width*4];
    return texture;
}
static id<MTLTexture> pictureFile(NSString *path,MTKTextureLoader *loader) {
    // In the memory of the card at once, so that no picture of a race waits for it.
    return [loader newTextureWithContentsOfURL:[NSURL fileURLWithPath:path] options:@{MTKTextureLoaderOptionSRGB:@NO,
        MTKTextureLoaderOptionGenerateMipmaps:@YES,MTKTextureLoaderOptionTextureStorageMode:@(MTLStorageModePrivate)} error:nil];
}
static id<MTLTexture> libraryPicture(NSDictionary *about,NSString *folder,id<MTLDevice> device,MTKTextureLoader *loader) {
    id<MTLTexture> texture=nil;
    if(about[@"rgba_file"])
        texture=plainPicture([NSData dataWithContentsOfFile:assetPath(folder,about[@"rgba_file"])],[about[@"width"] unsignedIntegerValue],[about[@"height"] unsignedIntegerValue],false,device);
    else texture=pictureFile(assetPath(folder,about[@"path"]),loader);
    if(!texture)throw std::runtime_error([[NSString stringWithFormat:@"Cannot load the picture %@",about[@"path"]] UTF8String]);
    return texture;
}
// Several at once, on all cores. make must not throw.
static std::vector<id<MTLTexture>> picturesOf(size_t count,id<MTLTexture> (^make)(size_t)) {
    std::vector<id<MTLTexture>> pictures(count);
    __strong id<MTLTexture> *results=pictures.data();
    dispatch_apply(count,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^(size_t n){@autoreleasepool{results[n]=make(n);}});
    return pictures;
}
static std::vector<id<MTLTexture>> libraryPictures(NSArray *items,NSString *folder,id<MTLDevice> device,MTKTextureLoader *loader) {
    if(![items isKindOfClass:NSArray.class])throw std::runtime_error("Invalid list of pictures");
    for(id item in items)if(![item isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid picture");
    auto pictures=picturesOf(items.count,^id<MTLTexture>(size_t n){
        try{return libraryPicture(items[n],folder,device,loader);}catch(const std::exception &){return nil;}
    });
    for(id<MTLTexture> picture:pictures)if(!picture)throw std::runtime_error("A picture of the library is missing");
    return pictures;
}

// The private packs name an enlarged picture after the numbers of the original.
static NSString *pictureDigest(id about) {
    static NSCharacterSet *others=[[NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdef"] invertedSet];
    NSString *digest=[about isKindOfClass:NSDictionary.class]?about[@"picture_sha256"]:nil;
    return [digest isKindOfClass:NSString.class] && digest.length==64 && [digest rangeOfCharacterFromSet:others].location==NSNotFound?digest:nil;
}

// Sheets, cut into pictures of one size: all rows of the first sheet, then those of the next. One texture holds them all.
static id<MTLTexture> stackOf(NSArray<id<MTLTexture>> *sheets,NSUInteger across,NSUInteger down,id<MTLCommandQueue> queue) {
    for(id<MTLTexture> sheet in sheets)if(sheet.width%across || sheet.height%down || sheet.width!=sheets[0].width || sheet.height!=sheets[0].height || sheet.pixelFormat!=sheets[0].pixelFormat)
        throw std::runtime_error("Sheets of pictures that do not fit together");
    const NSUInteger width=sheets[0].width/across,height=sheets[0].height/down,each=across*down;
    MTLTextureDescriptor *d=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:sheets[0].pixelFormat width:width height:height mipmapped:YES];
    d.textureType=MTLTextureType2DArray;d.arrayLength=each*sheets.count;d.storageMode=MTLStorageModePrivate;
    id<MTLTexture> stack=[queue.device newTextureWithDescriptor:d];
    if(!stack)throw std::runtime_error("No memory left for pictures");
    id<MTLCommandBuffer> command=[queue commandBuffer];
    id<MTLBlitCommandEncoder> copy=[command blitCommandEncoder];
    for(NSUInteger n=0;n<d.arrayLength;n++)
        [copy copyFromTexture:sheets[n/each] sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(n%each%across*width,n%each/across*height,0) sourceSize:MTLSizeMake(width,height,1)
                    toTexture:stack destinationSlice:n destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
    [copy generateMipmapsForTexture:stack];
    [copy endEncoding];[command commit];[command waitUntilCompleted];
    if(command.status!=MTLCommandBufferStatusCompleted)throw std::runtime_error("Pictures did not find their places");
    return stack;
}
// The same with sheets of the app.
static id<MTLTexture> pictureStack(NSArray<NSString *> *names,NSUInteger across,NSUInteger down,id<MTLCommandQueue> queue,MTKTextureLoader *loader) {
    NSMutableArray<id<MTLTexture>> *sheets=[NSMutableArray array];
    for(NSString *name in names){
        id<MTLTexture> sheet=pictureFile([[NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"RallyArt"] stringByAppendingPathComponent:name],loader);
        if(!sheet)throw std::runtime_error([[NSString stringWithFormat:@"Cannot use the picture %@",name] UTF8String]);
        [sheets addObject:sheet];
    }
    return stackOf(sheets,across,down,queue);
}

// Paintings and grains of the app. A course needs the same ones again after
// a restart, and each takes a while to decode. Keep as many as two courses use.
static id<MTLTexture> rallyArt(NSString *name,MTKTextureLoader *loader) {
    static std::mutex guard;
    static auto &recent=*new std::deque<std::pair<std::string,id<MTLTexture>>>;
    const std::string key=std::to_string(loader.device.registryID)+"/"+name.UTF8String;
    {
        std::lock_guard<std::mutex> lock(guard);
        const auto known=std::find_if(recent.begin(),recent.end(),[&](const auto &item){return item.first==key;});
        if(known!=recent.end()){
            const auto item=*known;
            recent.erase(known);recent.push_back(item);
            return item.second;
        }
    }
    // Whoever has pictures of his own in the app (RallyScenery.inc) can have paintings there, too.
    NSString *resources=NSBundle.mainBundle.resourcePath,*own=[resources stringByAppendingPathComponent:[@"RallyWorldHD" stringByAppendingPathComponent:name]];
    const bool replaced=[NSFileManager.defaultManager fileExistsAtPath:own];
    id<MTLTexture> art=pictureFile(replaced?own:[resources stringByAppendingPathComponent:[@"RallyArt" stringByAppendingPathComponent:name]],loader);
    if(!art)return nil;
    std::lock_guard<std::mutex> lock(guard);
    recent.emplace_back(key,art);
    if(recent.size()>32)recent.pop_front();
    return art;
}
