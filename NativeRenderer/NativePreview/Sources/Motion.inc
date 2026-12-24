// SPDX-License-Identifier: GPL-3.0-only
// The engine supplies absolute poses. Only the presentation between ticks is
// reconstructed here. See Rick Barber's docs/re/native/dynamics.md for the
// wheel-axis convention and the ambiguity above half a turn per sample.
// 0x8000 sprite roots use the original 2048-unit view-relative angles.
static float4x4 billboardRotation(float3 angles,simd::float3x3 camera) {
    float unit=2.f*(float)M_PI/2048;
    float pitch=asinf(std::clamp(-camera.columns[1].z,-1.f,1.f));
    float heading=atan2f(-camera.columns[0].z,camera.columns[2].z);
    float roll=atan2f(camera.columns[1].x,camera.columns[1].y);
    // The extractor uses Ry(-yaw) Rx(pitch) Rz(roll). Negate its
    // view-relative sprite yaw when converting to a SIMD axis angle.
    auto y=simd_quaternion((angles.y+1024)*unit-heading,(float3){0,1,0});
    auto x=simd_quaternion(angles.x*unit-pitch,(float3){1,0,0});
    auto z=simd_quaternion(2047*unit-roll,(float3){0,0,1});
    return simd_matrix4x4(simd_mul(simd_mul(y,x),z));
}

template<class T> static float forwardTravel(const T &a,const T &b) {
    return -simd_dot(b.position-a.position,simd_matrix3x3(b.rotation).columns[2]);
}

static float wrapAngle(float v) { return remainderf(v,2.f*(float)M_PI); }

// Split the local X axle from rotation about it. Euler pitch in the original
// representation can fold through 90 degrees even with fixed steering.
static float3 wheelAngles(simd::quatf q) {
    auto r=simd_matrix3x3(q);
    float3 axle=r.columns[0],up=r.columns[1];
    float steer=atan2f(axle.z,axle.x);
    float3 tangent={-sinf(steer),0,cosf(steer)};
    return {steer,atan2f(axle.y,hypotf(axle.x,axle.z)),
            atan2f(simd_dot(up,tangent),simd_dot(up,simd_cross(tangent,axle)))};
}
static simd::quatf wheelOrientation(float3 v) {
    return simd_mul(simd_mul(simd_quaternion(-v.x,(float3){0,1,0}),
                             simd_quaternion(v.y,(float3){0,0,1})),
                    simd_quaternion(v.z,(float3){1,0,0}));
}

static void learnWheelRate(const LocalPart &old,LocalPart &part,float travel) {
    part.spinRate=old.spinRate;
    float angle=wrapAngle(wheelAngles(part.rotation).z-wheelAngles(old.rotation).z);
    // A fast turn can wrap to a small angle of the opposite sign.
    // Learn only while both observed and predicted steps are unambiguous.
    constexpr float maxStep=2*M_PI/3;
    if(fabsf(travel)<20||fabsf(angle)<M_PI/12||fabsf(angle)>maxStep||
       fabsf(travel*part.spinRate)>maxStep)return;
    float measured=angle/travel;
    part.spinRate=part.spinRate==0?measured:.8f*part.spinRate+.2f*measured;
}

static void learnWheelRates(const CameraSample &prev,CameraSample &next) {
    if(next.t-prev.t>.1||next.t<prev.t)return;
    for(auto &[id,b]:next.cars){
        if(b.parts.empty()&&!b.wheel)continue;
        auto it=prev.cars.find(id);
        if(it==prev.cars.end()||it->second.model!=b.model)continue;
        const Pose &a=it->second;
        if(simd_distance(a.position,b.position)>4000.f)continue;
        if(a.wheel&&b.wheel){
            learnWheelRate(a.wheel->axle,b.wheel->axle,forwardTravel(a.wheel->chassis,b.wheel->chassis));
        }
        float travel=forwardTravel(a,b);
        for(auto &[slot,part]:b.parts){
            auto old=a.parts.find(slot);
            if(part.wheel&&old!=a.parts.end()&&old->second.wheel)learnWheelRate(old->second,part,travel);
        }
    }
}

static float4x4 partMatrix(const LocalPart &a,const LocalPart &b,float t,float travel) {
    auto q=simd_slerp(a.rotation,b.rotation,t);
    if(a.wheel&&b.wheel&&t>0&&t!=1){
        float3 from=wheelAngles(a.rotation),to=wheelAngles(b.rotation);
        if(std::max(fabsf(from.y),fabsf(to.y))<M_PI/3){
            float3 delta=to-from;
            for(int i=0;i<3;i++)delta[i]=wrapAngle(delta[i]);
            // Resolve fast spins with previous observed motion only. Locked
            // wheels and very small deltas never get a synthetic extra turn.
            if(a.spinRate!=0&&fabsf(delta.z)>M_PI_2){
                float expected=travel*a.spinRate;
                float other=delta.z-copysignf(2.f*(float)M_PI,delta.z);
                if(fabsf(other-expected)<fabsf(delta.z-expected))delta.z=other;
            }
            q=wheelOrientation(from+t*delta);
        }
    }
    float4x4 model=simd_matrix4x4(q);
    float3 p=simd_mix(a.position,b.position,t);
    model.columns[3]={p.x,p.y,p.z,1};
    return model;
}

// Live frames and exported scenes use 16 bits. Replay sources hold the
// original unsigned dword. Zero is a real tick, distinct from missing data.
static AnimationClock readAnimationClock(NSDictionary *object) {
    if(![object isKindOfClass:NSDictionary.class])return std::nullopt;
    id value=object[@"animation_clock"];
    if(!value)return std::nullopt;
    if(![value isKindOfClass:NSNumber.class]||CFGetTypeID((__bridge CFTypeRef)value)==CFBooleanGetTypeID())
        throw std::runtime_error("Invalid animation clock type");
    double clock=[value doubleValue];
    if(!std::isfinite(clock)||floor(clock)!=clock||clock<0||clock>UINT32_MAX)
        throw std::runtime_error("Invalid animation clock range");
    return static_cast<uint16_t>(static_cast<uint32_t>(clock));
}

// Older resampled replays omit the clock from generated frames but retain
// the original bracket times and the full captured samples.
static std::map<double,uint16_t> recordedClocks(NSArray *captures) {
    std::map<double,uint16_t> clocks;
    if(![captures isKindOfClass:NSArray.class])return clocks;
    if(captures.count>100000)throw std::runtime_error("Oversized captured sample table");
    for(NSDictionary *entry in captures){
        if(![entry isKindOfClass:NSDictionary.class])continue;
        auto clock=readAnimationClock(entry[@"source"]);
        id time=entry[@"t"];
        if(clock&&[time isKindOfClass:NSNumber.class]&&std::isfinite([time doubleValue]))
            clocks.emplace([time doubleValue],*clock);
    }
    return clocks;
}

static AnimationClock replayClock(NSDictionary *sample,const std::map<double,uint16_t> &recorded) {
    NSDictionary *source=sample[@"source"];
    if(auto clock=readAnimationClock(source))return clock;
    if(![source isKindOfClass:NSDictionary.class])return std::nullopt;
    NSArray *bracket=source[@"bracket_times"];
    if([bracket isKindOfClass:NSArray.class]&&bracket.count==2&&[bracket[0] isKindOfClass:NSNumber.class]){
        double t=[bracket[0] doubleValue];
        if(std::isfinite(t)){
            auto it=recorded.find(t);
            if(it!=recorded.end())return it->second;
        }
    }
    return std::nullopt;
}

static std::vector<NSInteger> textureFrames(NSArray *values,NSUInteger count,NSInteger base) {
    if(!values)return {};
    if(![values isKindOfClass:NSArray.class]||!values.count||values.count>1024||!count)
        throw std::runtime_error("Invalid animation texture list");
    std::vector<NSInteger> frames;
    for(id value in values)frames.push_back(base+integerField(value,0,(int32_t)count-1));
    return frames;
}

static NSInteger animationTexture(const std::vector<NSInteger> &frames,int32_t animation,uint32_t clock) {
    uint32_t phase=animation<0?(clock&0x3fff):((animation&0x60000)?(animation&0xffff):animation)>>2;
    return frames.at((frames.size()*std::min(phase,0x3fffu))>>14);
}

static NSInteger animatedTextureOrDefault(const Batch &batch,int32_t selector,AnimationClock clock) {
    if(selector<0&&!clock)return batch.texture;
    return animationTexture(batch.animationTextures,selector,clock.value_or(0));
}

// Original world frames include reflected bases. Preserve the complete authored
// transform, including handedness, and select it on the guest clock.
static std::vector<float4x4> placementFrames(NSArray *frames,size_t &budget) {
    if(!frames)return {};
    if(![frames isKindOfClass:NSArray.class]||!frames.count||frames.count>2048||frames.count>budget)
        throw std::runtime_error("Invalid world animation frame count");
    budget-=frames.count;
    std::vector<float4x4> result;
    result.reserve(frames.count);
    for(NSArray *values in frames){
        if(![values isKindOfClass:NSArray.class]||values.count!=12)
            throw std::runtime_error("Invalid world animation frame");
        float4x4 m=matrix_identity_float4x4;
        for(int k=0;k<12;k++){
            id value=values[k];
            if(![value isKindOfClass:NSNumber.class]||!std::isfinite([value floatValue])||
               fabsf([value floatValue])>(k<9?1.01f:2147483648.f))
                throw std::runtime_error("Invalid world animation component");
            if(k<9)m.columns[k%3][k/3]=[value floatValue];
            else m.columns[3][k-9]=[value floatValue];
        }
        if(fabsf(fabsf(simd_determinant(m))-1)>.02f)throw std::runtime_error("Invalid placement basis");
        result.push_back(m);
    }
    return result;
}

static float4x4 placementAt(const std::vector<float4x4> &frames,uint32_t clock) {
    if(frames.empty())return matrix_identity_float4x4;
    return frames.at((frames.size()*(clock&0xffffu))>>16);
}

// Furthest: 1 ends at the newest sample. More carries on behind it, on the same way.
static double sampleInterval(const std::vector<CameraSample> &samples,double at,
                             size_t &sampleA,size_t &sampleB,float &replayAlpha,float furthest=1.f) {
    auto upper=std::upper_bound(samples.begin(),samples.end(),at,[](double t,const CameraSample &v){return t<v.t;});
    sampleB=std::min((size_t)(upper-samples.begin()),samples.size()-1);sampleA=sampleB?sampleB-1:0;
    double span=samples[sampleB].t-samples[sampleA].t;
    replayAlpha=span<=0?0:std::clamp((float)((at-samples[sampleA].t)/span),0.f,furthest);
    return span;
}
