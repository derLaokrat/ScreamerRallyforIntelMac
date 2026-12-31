// SPDX-License-Identifier: GPL-3.0-only
// Land made of matters: meadows, the floor of a wood, scree, rock and snow (rallyTerrainFragment in
// World.metal). A guest that has such land brings its corners with a normal, how much of each matter
// lies there and how much light comes there, and one picture of each matter that repeats.

struct TerrainCorner { float x,y,z;uint32_t normal,cover,light; };
static_assert(sizeof(TerrainCorner)==24,"A corner of the land has 24 bytes");
struct TerrainLook { float4 sizes[2],edges[4],tints[4]; };       // the same as Terrain in World.metal
struct Terrain {
    struct Patch { uint32_t first,count;float3 middle;float reach; };
    id<MTLBuffer> corners=nil,indices=nil;
    std::vector<Patch> patches;                                  // an eye draws those that it can see
    id<MTLTexture> matters=nil,noise=nil;
    TerrainLook look={};
};

// Its triangles close to the road go to `solid`, because no camera may dive into them.
static std::shared_ptr<const Terrain> loadTerrain(NSDictionary *about,NSString *folder,const std::vector<float3> &line,std::vector<RallyGround::Triangle> &solid,
                                                  id<MTLCommandQueue> queue,MTKTextureLoader *loader) {
    if(!about)return nullptr;
    NSArray *patches=[about isKindOfClass:NSDictionary.class]?about[@"patches"]:nil,*look=about[@"look"],*matters=about[@"matters"];
    if(![patches isKindOfClass:NSArray.class] || ![look isKindOfClass:NSArray.class] || ![matters isKindOfClass:NSArray.class] || matters.count!=6)throw std::runtime_error("Invalid land");
    auto land=std::make_shared<Terrain>();
    if(look.count*sizeof(float)!=sizeof(TerrainLook))throw std::runtime_error("Invalid look of the land");
    for(NSUInteger n=0;n<look.count;n++){
        if(![look[n] isKindOfClass:NSNumber.class] || !std::isfinite([look[n] floatValue]))throw std::runtime_error("Invalid look of the land");
        reinterpret_cast<float *>(&land->look)[n]=[look[n] floatValue];
    }
    const auto corners=numbersFromFile<TerrainCorner>(assetPath(folder,about[@"corners"]));
    const auto indices=numbersFromFile<uint32_t>(assetPath(folder,about[@"triangles"]));
    for(const auto &c:corners)if(!std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z))throw std::runtime_error("Invalid corner of the land");
    for(uint32_t index:indices)if(index>=corners.size())throw std::runtime_error("Land without a corner");
    auto at=[&](size_t n){const auto &c=corners[indices[n]];return (float3){c.x,c.y,c.z};};
    constexpr float close=150*426;                               // of the road, in units
    size_t first=0;
    for(id value in patches){
        const auto count=(size_t)integerField(value,3);
        if(count%3 || count>indices.size()-first)throw std::runtime_error("Invalid patch of land");
        float3 low={INFINITY,INFINITY,INFINITY},high=-low;
        for(size_t n=first;n<first+count;n++){low=simd_min(low,at(n));high=simd_max(high,at(n));}
        const Terrain::Patch patch={(uint32_t)first,(uint32_t)count,(low+high)*.5f,simd_length(high-low)*.5f};
        land->patches.push_back(patch);
        if(std::any_of(line.begin(),line.end(),[&](const float3 &point){return hypotf(point.x-patch.middle.x,point.z-patch.middle.z)<patch.reach+close;})){
            auto corner=[&](size_t n){const float3 p=at(n);return RallyGround::Corner{p.x,p.y,p.z};};
            for(size_t n=first;n<first+count;n+=3)solid.push_back({corner(n),corner(n+1),corner(n+2)});
        }
        first+=count;
    }
    if(first!=indices.size())throw std::runtime_error("Land outside its patches");
    land->corners=meshBuffer(corners,queue.device);land->indices=meshBuffer(indices,queue.device);
    NSMutableArray<id<MTLTexture>> *pictures=[NSMutableArray array];
    for(id name in matters){
        id<MTLTexture> picture=pictureFile(assetPath(folder,name),loader);
        if(!picture)throw std::runtime_error("A picture of the land is missing");
        [pictures addObject:picture];
    }
    land->matters=stackOf(pictures,1,1,queue);
    land->noise=pictureFile(assetPath(folder,about[@"noise"]),loader);
    if(!land->noise)throw std::runtime_error("The noise of the land is missing");
    return land;
}
