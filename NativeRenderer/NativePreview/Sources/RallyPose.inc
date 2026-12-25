// SPDX-License-Identifier: GPL-3.0-only
// Where everything is that moves, also between two steps of the game. It gives
// the places, thirty-three times a second. Only the way from one to the next is
// made here. See Rick Barber's docs/re/native/dynamics.md for the axis of the
// wheels and for what cannot be known above half a turn in one step.

struct Part {
    int slot=0;
    float3 position;
    simd::quatf rotation;
    bool wheel=false;
    float spin=0;           // of a wheel: radians since the step before
};
struct Pose {
    int car=-1;             // which of the five cars, or
    std::string effect;     // the name of a model from the course: dust, a shadow, a mark
    float3 position={0,0,0};
    simd::quatf rotation;
    float2 reflectionScroll={0,0};
    uint32_t reflectionPhase=0;
    int32_t animation=-1;
    std::vector<Part> parts;
    bool billboard=false;   // looks at the eye
};
struct Projection { float width=640,height=480,fx=256,fy=307.2f,cx=319,cy=312,nearZ=128; };
struct ViewCamera {
    bool valid=false;
    float3 eye={0,0,0};
    simd::float3x3 rotation=matrix_identity_float3x3;
    Projection projection;
};
// Each picture looks at the last few states of the game. They share their cars
// instead of copying them. Whoever changes some gets a set of their own.
class Actors {
    using Map=std::map<std::string,Pose>;
    std::shared_ptr<Map> all;
    const Map &seen()const{static const Map none;return all?*all:none;}
    Map &own(){
        if(!all)all=std::make_shared<Map>();
        else if(all.use_count()>1)all=std::make_shared<Map>(*all);
        return *all;
    }
public:
    Map::const_iterator begin()const{return seen().begin();}
    Map::const_iterator end()const{return seen().end();}
    Map::iterator begin(){return own().begin();}
    Map::iterator end(){return own().end();}
    const Pose *find(const std::string &id)const{const auto it=seen().find(id);return it==seen().end()?nullptr:&it->second;}
    size_t size()const{return seen().size();}
    bool empty()const{return seen().empty();}
    bool add(const std::string &id,Pose pose){return own().emplace(id,std::move(pose)).second;}
};
struct CameraSample { double t=0;ViewCamera main,rear;Actors things;uint16_t animationClock=0;double gameClock=-1; };

static float3 vector3(NSArray *a) {
    if(![a isKindOfClass:NSArray.class] || a.count!=3)throw std::runtime_error("Expected three coordinates");
    float3 v;
    for(int n=0;n<3;n++){
        if(![a[(NSUInteger)n] isKindOfClass:NSNumber.class])throw std::runtime_error("Coordinates must be numeric");
        v[n]=(float)[a[(NSUInteger)n] doubleValue];
        if(!std::isfinite(v[n]))throw std::runtime_error("Non-finite coordinate");
    }
    return v;
}
static int32_t integerField(id value,int32_t minimum=INT32_MIN,int32_t maximum=INT32_MAX) {
    if(![value isKindOfClass:NSNumber.class])throw std::runtime_error("Missing whole number");
    const double v=[value doubleValue];
    if(!std::isfinite(v) || floor(v)!=v || v<minimum || v>maximum)throw std::runtime_error("Invalid whole number");
    return (int32_t)v;
}
static simd::float3x3 rotationFromJSON(NSArray *values) {
    if(![values isKindOfClass:NSArray.class] || values.count!=9)throw std::runtime_error("A rotation has nine numbers");
    simd::float3x3 rotation;
    for(NSUInteger n=0;n<9;n++){
        if(![values[n] isKindOfClass:NSNumber.class] || !std::isfinite([values[n] floatValue]))throw std::runtime_error("Invalid rotation");
        rotation.columns[n%3][n/3]=[values[n] floatValue];
    }
    const auto identity=simd_transpose(rotation)*rotation;float error=0;
    for(int col=0;col<3;col++)for(int row=0;row<3;row++)error=std::max(error,fabsf(identity.columns[col][row]-(row==col?1.f:0.f)));
    if(error>.01f)throw std::runtime_error("A rotation has to keep all angles");
    return rotation;
}
static simd::quatf orientationFromJSON(NSArray *values) {
    const auto rotation=rotationFromJSON(values);
    if(simd_determinant(rotation)<0)throw std::runtime_error("A rotation must not mirror");
    return simd_normalize(simd_quaternion(rotation));
}
static Part partFromJSON(NSDictionary *j) {
    if(![j isKindOfClass:NSDictionary.class])throw std::runtime_error("Invalid car part");
    return {integerField(j[@"slot"],0,12),vector3(j[@"position"]),orientationFromJSON(j[@"rotation"]),(bool)[j[@"wheel"] isEqual:@YES]};
}

// ---- between two steps -----------------------------------------------------
// A cloud of dust looks at the eye.
static simd::float3x3 billboardRotation(simd::float3x3 camera) {
    const float pitch=asinf(std::clamp(-camera.columns[1].z,-1.f,1.f));
    const float heading=atan2f(-camera.columns[0].z,camera.columns[2].z);
    const float roll=atan2f(camera.columns[1].x,camera.columns[1].y);
    const auto y=simd_quaternion((float)M_PI-heading,(float3){0,1,0});
    const auto x=simd_quaternion(-pitch,(float3){1,0,0}),z=simd_quaternion(-roll,(float3){0,0,1});
    return simd_matrix3x3(simd_mul(simd_mul(y,x),z));
}
static float wrapAngle(float v) { return remainderf(v,2.f*(float)M_PI); }

// Separate the axle from the turn about it. The angles of the original can fold
// over at a right angle although nobody steers.
static float3 wheelAngles(simd::quatf q) {
    const auto r=simd_matrix3x3(q);
    const float3 axle=r.columns[0],up=r.columns[1];
    const float steer=atan2f(axle.z,axle.x);
    const float3 tangent={-sinf(steer),0,cosf(steer)};
    return {steer,atan2f(axle.y,hypotf(axle.x,axle.z)),
            atan2f(simd_dot(up,tangent),simd_dot(up,simd_cross(tangent,axle)))};
}
static simd::quatf wheelOrientation(float3 v) {
    return simd_mul(simd_mul(simd_quaternion(-v.x,(float3){0,1,0}),simd_quaternion(v.y,(float3){0,0,1})),simd_quaternion(v.z,(float3){1,0,0}));
}
static float4x4 matrixAt(simd::quatf rotation,float3 position) {
    float4x4 matrix=simd_matrix4x4(rotation);
    matrix.columns[3]=(float4){position.x,position.y,position.z,1};
    return matrix;
}
static float4x4 poseMatrix(const Pose &a,const Pose &b,float t) {
    return matrixAt(simd_slerp(a.rotation,b.rotation,std::max(t,0.f)),simd_mix(a.position,b.position,t));
}
static float4x4 partMatrix(const Part &a,const Part &b,float t) {
    auto turn=simd_slerp(a.rotation,b.rotation,t);
    if(a.wheel && b.wheel && t>0 && t<1){
        const float3 from=wheelAngles(a.rotation),to=wheelAngles(b.rotation);
        if(std::max(fabsf(from.y),fabsf(to.y))<M_PI/3){
            float3 delta=to-from;
            for(int i=0;i<3;i++)delta[i]=wrapAngle(delta[i]);
            // A fast turn can look like a small one the other way. The game knows how far it was.
            delta.z+=2.f*(float)M_PI*roundf((b.spin-delta.z)/(2.f*(float)M_PI));
            turn=wheelOrientation(from+t*delta);
        }
    }
    return matrixAt(turn,simd_mix(a.position,b.position,t));
}
static float2 reflectionScroll(const Pose &a,const Pose &b,float t) {
    float2 delta=b.reflectionScroll-a.reflectionScroll;
    for(int n=0;n<2;n++)delta[n]-=roundf(delta[n]);
    return a.reflectionScroll+t*delta;
}

// Things of a course that move by themselves run with the clock of the game.
static NSInteger frameAt(const std::vector<NSInteger> &frames,int32_t animation,uint16_t clock) {
    const uint32_t phase=animation<0?(clock&0x3fff):((animation&0x60000)?(animation&0xffff):animation)>>2;
    return frames[(frames.size()*std::min(phase,0x3fffu))>>14];
}
static float4x4 placementAt(const std::vector<float4x4> &frames,uint16_t clock) {
    return frames.empty()?matrix_identity_float4x4:frames[(frames.size()*clock)>>16];
}

// Between which two steps a moment lies, and how far from one to the other.
static double sampleInterval(const std::vector<CameraSample> &samples,double at,size_t &a,size_t &b,float &share) {
    const auto upper=std::upper_bound(samples.begin(),samples.end(),at,[](double t,const CameraSample &v){return t<v.t;});
    b=std::min((size_t)(upper-samples.begin()),samples.size()-1);a=b?b-1:0;
    const double span=samples[b].t-samples[a].t;
    share=span<=0?0:std::clamp((float)((at-samples[a].t)/span),0.f,1.f);
    return span;
}
