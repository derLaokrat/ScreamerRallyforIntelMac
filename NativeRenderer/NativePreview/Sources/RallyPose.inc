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
    float spinRate=0;       // signed radians per unit of forward travel
    float spun=NAN;         // radians since the step before, where the game says so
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
    bool billboard=false;
    float3 angles={0,0,0};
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
static Pose poseFromJSON(NSDictionary *j) {
    Pose pose;
    if(j[@"car"])pose.car=integerField(j[@"car"],0,4);
    else if([j[@"effect"] isKindOfClass:NSString.class] && [j[@"effect"] length]<=16)pose.effect=[j[@"effect"] UTF8String];
    else throw std::runtime_error("A thing without a model");
    pose.position=vector3(j[@"position"]);pose.rotation=orientationFromJSON(j[@"rotation"]);
    if(NSArray *scroll=j[@"reflection_scroll"]){
        if(![scroll isKindOfClass:NSArray.class] || scroll.count!=2)throw std::runtime_error("Invalid reflection");
        for(NSUInteger n=0;n<2;n++)pose.reflectionScroll[(int)n]=std::clamp([scroll[n] floatValue],0.f,1.f);
    }
    if(j[@"reflection_phase"])pose.reflectionPhase=(uint32_t)integerField(j[@"reflection_phase"],0,65535);
    if(j[@"animation"])pose.animation=integerField(j[@"animation"]);
    if(j[@"billboard_angles"]){pose.angles=vector3(j[@"billboard_angles"]);pose.billboard=true;}
    NSArray *parts=j[@"parts"]?:@[];
    if(![parts isKindOfClass:NSArray.class] || parts.count>13)throw std::runtime_error("Invalid car parts");
    for(NSDictionary *part in parts)pose.parts.push_back(partFromJSON(part));
    return pose;
}

// ---- between two steps -----------------------------------------------------
// A cloud of dust looks at the eye. Its angles are those of the original.
static simd::float3x3 billboardRotation(float3 angles,simd::float3x3 camera) {
    const float unit=2.f*(float)M_PI/2048;
    const float pitch=asinf(std::clamp(-camera.columns[1].z,-1.f,1.f));
    const float heading=atan2f(-camera.columns[0].z,camera.columns[2].z);
    const float roll=atan2f(camera.columns[1].x,camera.columns[1].y);
    // The bridge uses Ry(-yaw) Rx(pitch) Rz(roll), so the yaw of a picture that
    // is given relative to the view changes its sign for an angle of simd.
    const auto y=simd_quaternion((angles.y+1024)*unit-heading,(float3){0,1,0});
    const auto x=simd_quaternion(angles.x*unit-pitch,(float3){1,0,0});
    const auto z=simd_quaternion(2047*unit-roll,(float3){0,0,1});
    return simd_matrix3x3(simd_mul(simd_mul(y,x),z));
}
template<class T> static float forwardTravel(const T &a,const T &b) {
    return -simd_dot(b.position-a.position,simd_matrix3x3(b.rotation).columns[2]);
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
static void learnWheelRate(const Part &old,Part &part,float travel) {
    part.spinRate=old.spinRate;
    const float angle=wrapAngle(wheelAngles(part.rotation).z-wheelAngles(old.rotation).z);
    // A fast turn can look like a small one the other way. Learn only while
    // neither what is seen nor what is expected leaves a doubt.
    constexpr float maxStep=2*M_PI/3;
    if(fabsf(travel)<20 || fabsf(angle)<M_PI/12 || fabsf(angle)>maxStep || fabsf(travel*part.spinRate)>maxStep)return;
    const float measured=angle/travel;
    part.spinRate=part.spinRate==0?measured:.8f*part.spinRate+.2f*measured;
}
static void learnWheelRates(const CameraSample &before,CameraSample &next) {
    if(next.t-before.t>.1 || next.t<before.t)return;
    for(auto &[id,b]:next.things){
        const Pose *a=before.things.find(id);
        if(b.car<0 || !a || a->car!=b.car || a->parts.size()!=b.parts.size() || simd_distance(a->position,b.position)>4000.f)continue;
        const float travel=forwardTravel(*a,b);
        for(size_t n=0;n<b.parts.size();n++)
            if(b.parts[n].wheel && a->parts[n].wheel && std::isnan(b.parts[n].spun))learnWheelRate(a->parts[n],b.parts[n],travel);
    }
}
static float4x4 matrixAt(simd::quatf rotation,float3 position) {
    float4x4 matrix=simd_matrix4x4(rotation);
    matrix.columns[3]=(float4){position.x,position.y,position.z,1};
    return matrix;
}
static float4x4 poseMatrix(const Pose &a,const Pose &b,float t) {
    return matrixAt(simd_slerp(a.rotation,b.rotation,std::max(t,0.f)),simd_mix(a.position,b.position,t));
}
static float4x4 partMatrix(const Part &a,const Part &b,float t,float travel) {
    auto turn=simd_slerp(a.rotation,b.rotation,t);
    if(a.wheel && b.wheel && t>0 && t!=1){
        const float3 from=wheelAngles(a.rotation),to=wheelAngles(b.rotation);
        if(std::max(fabsf(from.y),fabsf(to.y))<M_PI/3){
            float3 delta=to-from;
            for(int i=0;i<3;i++)delta[i]=wrapAngle(delta[i]);
            // The new game says how far a wheel has turned. For the original only
            // what was seen before decides about a fast turn. A locked wheel and
            // a small step never get one that nobody saw.
            if(!std::isnan(b.spun))delta.z+=2.f*(float)M_PI*roundf((b.spun-delta.z)/(2.f*(float)M_PI));
            else if(a.spinRate!=0 && fabsf(delta.z)>M_PI_2){
                const float expected=travel*a.spinRate,other=delta.z-copysignf(2.f*(float)M_PI,delta.z);
                if(fabsf(other-expected)<fabsf(delta.z-expected))delta.z=other;
            }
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

// Furthest: 1 ends at the newest sample. More carries on behind it, on the same way.
static double sampleInterval(const std::vector<CameraSample> &samples,double at,size_t &a,size_t &b,float &share,float furthest) {
    const auto upper=std::upper_bound(samples.begin(),samples.end(),at,[](double t,const CameraSample &v){return t<v.t;});
    b=std::min((size_t)(upper-samples.begin()),samples.size()-1);a=b?b-1:0;
    const double span=samples[b].t-samples[a].t;
    share=span<=0?0:std::clamp((float)((at-samples[a].t)/span),0.f,furthest);
    return span;
}
