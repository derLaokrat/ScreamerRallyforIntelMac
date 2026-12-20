// Match the two authored layers by body and position. Their triangulations
// differ, so applying both materials to the tint mesh avoids coplanar flicker.
// All indices were bounds-checked when loading the scene.
static size_t prepareRallyGlass(std::vector<Batch> &batches, size_t firstCar,
                                const Vertex *vertices, const uint32_t *indices,
                                std::vector<float> &normals, const std::set<NSInteger> &installed) {
    if(installed.empty())return 0;
    using Point=std::tuple<float,float,float>;
    auto point=[&](uint32_t i){const auto &v=vertices[i];return Point{v.x,v.y,v.z};};
    size_t count=0;
    for(size_t i=firstCar;i<batches.size();++i){
        Batch &env=batches[i];
        if(!env.s1Reflection || env.partSlot<0 || !installed.count(env.texture))continue;
        if(std::any_of(env.reflectionTextures.begin(),env.reflectionTextures.end(),
                       [&](NSInteger index){return !installed.count(index);}))continue;
        std::map<Point,std::vector<float3>> samples;
        for(size_t j=env.first;j<size_t(env.first)+env.count;++j){
            auto v=indices[j];size_t n=size_t(v)*3;
            samples[point(v)].push_back((float3){normals[n],normals[n+1],normals[n+2]});
        }
        std::vector<Batch *> panes;
        std::map<uint32_t,float3> mapped;
        std::set<Point> covered;
        for(size_t k=firstCar;k<batches.size();++k){
            Batch &b=batches[k];
            // Split hatches use the second body slot in the same local space.
            // Restrict cross-slot matches to a complete set of pane vertices.
            bool hatch=env.partSlot==0 && b.partSlot==1;
            if(b.instance!=env.instance || (b.partSlot!=env.partSlot && !hatch) ||
               b.blendMode!=BlendMode::Alpha || !installed.count(b.texture))continue;
            if(hatch && !std::all_of(indices+b.first,indices+b.first+b.count,
                    [&](uint32_t v){return samples.count(point(v));}))continue;
            // A pillar can share coordinates with another pane but have
            // a different normal. Select the normal nearest this pane's mean.
            float3 axis={0,0,0};
            for(size_t j=b.first;j<size_t(b.first)+b.count;++j){
                auto it=samples.find(point(indices[j]));
                if(it!=samples.end())for(auto n:it->second)axis+=n;
            }
            if(simd_length_squared(axis)<.01f)continue;
            panes.push_back(&b);
            for(size_t j=b.first;j<size_t(b.first)+b.count;++j){
                auto v=indices[j];auto it=samples.find(point(v));
                // Painted hatch edges can extend past the reflective area.
                float3 best=simd_normalize(axis);
                if(it!=samples.end()){
                    covered.insert(it->first);
                    best=*std::max_element(it->second.begin(),it->second.end(),
                        [&](float3 a,float3 b){return simd_dot(a,axis)<simd_dot(b,axis);});
                }
                if(simd_length_squared(best)>.01f)mapped[v]=best;
                else mapped[v]=simd_normalize(axis);
            }
        }
        if(covered.size()!=samples.size() || panes.empty())continue;
        for(const auto &[vertex,n]:mapped){
            const size_t offset=size_t(vertex)*3;
            for(int d=0;d<3;d++)normals[offset+d]=n[d];
        }
        for(auto *b:panes){
            b->glassEnvironment=i;
            b->blend=false;
            b->blendMode=BlendMode::Opaque;
            ++count;
        }
        env.combinedGlass=true;
    }
    return count;
}
