// SPDX-License-Identifier: GPL-3.0-only
// The loader's side of RallyShape: every car of a Rally race with its original
// pictures. The files of the scene are never changed.

static RallyShape::Image originalPicture(NSDictionary *metadata,NSString *folder) {
    RallyShape::Image image;
    const NSUInteger w=[metadata[@"width"] unsignedIntegerValue],h=[metadata[@"height"] unsignedIntegerValue];
    if(!w || !h || w>1024 || h>1024 || ![metadata[@"path"] isKindOfClass:NSString.class])return image;
    NSData *data=[NSData dataWithContentsOfFile:assetPath(folder,metadata[@"path"])];
    NSBitmapImageRep *file=data.length?[NSBitmapImageRep imageRepWithData:data]:nil;
    CGImageRef picture=file.CGImage;
    if(!picture || CGImageGetWidth(picture)!=w || CGImageGetHeight(picture)!=h)return image;
    std::vector<uint8_t> pixels(w*h*4);
    CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
    CGContextRef context=CGBitmapContextCreate(pixels.data(),w,h,8,w*4,space,(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    CGColorSpaceRelease(space);
    if(!context)return image;
    CGContextDrawImage(context,CGRectMake(0,0,w,h),picture);
    CGContextRelease(context);
    // Cut-out pictures are either there or not, so nothing is lost to the
    // multiplied alpha.
    image.width=(int)w;image.height=(int)h;image.rgba=std::move(pixels);
    return image;
}

// Returns the number of cars with a new shape. Batches keep their place in the
// list, and new pieces follow at its end.
static size_t reshapeRallyCars(std::vector<Batch> &batches,size_t firstCar,NSDictionary *scene,NSString *folder,NSArray *instances,
                               NSInteger textureBase,NSMutableData *vertices,NSMutableData *indices,std::vector<float> &normals) {
    static_assert(sizeof(RallyShape::Point)==sizeof(Vertex),"Both describe the vertex of a scene file");
    NSArray *metadata=scene[@"textures"];
    std::map<NSInteger,RallyShape::Image> pictures;
    size_t reshaped=0;
    for(NSUInteger car=0;car<instances.count;car++){
        NSArray *names=instances[car][@"part_names"],*placements=instances[car][@"parts"];
        if(![names isKindOfClass:NSArray.class] || ![placements isKindOfClass:NSArray.class] || !names.count || names.count!=placements.count)continue;
        std::vector<RallyShape::Part> parts;
        for(NSUInteger n=0;n<names.count;n++){
            if(![names[n] isKindOfClass:NSString.class] || ![names[n] length])break;
            const float3 at=vector3(placements[n][@"position"]);
            parts.push_back({[names[n] UTF8String],{at.x,at.y,at.z}});
        }
        if(parts.size()!=names.count)continue;
        // This car alone, with its own points and pictures.
        RallyShape::Mesh mesh;
        std::vector<RallyShape::Batch> shape;std::vector<size_t> place;
        std::vector<RallyShape::Image> images;std::map<NSInteger,int> known;
        std::map<uint32_t,uint32_t> local;
        const auto *points=(const Vertex *)vertices.bytes;const auto *order=(const uint32_t *)indices.bytes;
        for(size_t n=firstCar;n<batches.size();n++){
            const Batch &b=batches[n];
            if(b.instance!=(NSInteger)car)continue;
            if(b.partSlot<0 || (size_t)b.partSlot>=parts.size()){shape.clear();break;}
            RallyShape::Batch piece;
            piece.first=(uint32_t)mesh.indices.size();piece.count=b.count;piece.part=b.partSlot;
            piece.cutout=b.alphaTest>0;piece.reflection=b.s1Reflection;piece.doubleSided=b.doubleSided;
            piece.glass=b.s1Reflection || b.blend || b.glassEnvironment>=0;
            // Only cut-out pictures say something about the shape.
            if(b.texture>=textureBase && piece.cutout){
                auto it=known.find(b.texture);
                if(it==known.end()){
                    auto &picture=pictures[b.texture];
                    if(!picture.width)picture=originalPicture(metadata[(NSUInteger)(b.texture-textureBase)],folder);
                    it=known.emplace(b.texture,picture.width?(int)images.size():-1).first;
                    if(picture.width)images.push_back(picture);
                }
                piece.image=it->second;
                piece.cutout=piece.image>=0;
            }else if(b.texture>=0){
                piece.image=-2;     // has a picture, but it does not matter which
            }
            for(uint32_t i=0;i<b.count;i++){
                const uint32_t v=order[b.first+i];
                auto entry=local.emplace(v,(uint32_t)mesh.points.size());
                if(entry.second){
                    RallyShape::Point p;memcpy(&p,&points[v],sizeof p);mesh.points.push_back(p);
                    mesh.normals.insert(mesh.normals.end(),&normals[(size_t)v*3],&normals[(size_t)v*3]+3);
                }
                mesh.indices.push_back(entry.first->second);
            }
            shape.push_back(piece);place.push_back(n);
        }
        const size_t before=mesh.points.size();
        if(shape.empty() || !RallyShape::reshape(mesh,shape,parts,images))continue;
        const uint32_t base=(uint32_t)(vertices.length/sizeof(Vertex));
        if((size_t)base+mesh.points.size()-before>UINT32_MAX)throw std::runtime_error("Combined mesh too large");
        for(size_t n=0;n<shape.size();n++){
            const auto &piece=shape[n];
            if(!piece.changed)continue;
            if(n>=place.size()){
                place.push_back(batches.size());
                batches.push_back(batches[place[(size_t)piece.source]]);
            }
            Batch &b=batches[place[n]];
            b.first=(uint32_t)(indices.length/sizeof(uint32_t));b.count=piece.count;
            b.partSlot=piece.part;b.gear=runningGear(names[(NSUInteger)piece.part]);b.doubleSided=piece.doubleSided;
            float3 low={INFINITY,INFINITY,INFINITY},high=-low;
            std::vector<uint32_t> moved(piece.count);
            for(uint32_t i=0;i<piece.count;i++){
                const uint32_t v=mesh.indices[piece.first+i];
                if(v<before)throw std::runtime_error("A reshaped car still uses an old point");
                const float3 at={mesh.points[v].x,mesh.points[v].y,mesh.points[v].z};
                low=simd_min(low,at);high=simd_max(high,at);
                moved[i]=base+v-(uint32_t)before;
            }
            b.center=(low+high)*.5f;
            [indices appendBytes:moved.data() length:moved.size()*sizeof(uint32_t)];
        }
        [vertices appendBytes:&mesh.points[before] length:(mesh.points.size()-before)*sizeof(Vertex)];
        normals.insert(normals.end(),mesh.normals.begin()+(long)before*3,mesh.normals.end());
        reshaped++;
    }
    return reshaped;
}
