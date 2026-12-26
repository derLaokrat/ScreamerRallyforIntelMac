// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <vector>

// A slightly more real shape for the cars of Screamer Rally: turned tyres with
// a recessed rim, wheel wells and arches, straight sides, softer sheet metal, and
// spoilers with some thickness. Everything is worked out from the original model when a race
// is loaded, and every picture keeps its place on the car. Nothing here needs
// the system, so that it can be looked at without a Mac.
namespace RallyShape {

using Vec=std::array<double,3>;
inline Vec operator+(const Vec &a,const Vec &b){return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
inline Vec operator-(const Vec &a,const Vec &b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
inline Vec operator*(const Vec &a,double k){return {a[0]*k,a[1]*k,a[2]*k};}
inline double dot(const Vec &a,const Vec &b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline Vec cross(const Vec &a,const Vec &b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
inline double length(const Vec &a){return std::sqrt(dot(a,a));}

struct Point { float x,y,z,u,v,r,g,b,a; };      // the vertex of the scene files
struct Image {                                  // an original picture, straight alpha
    int width=0,height=0;std::vector<uint8_t> rgba;
    const uint8_t *at(double u,double v)const{
        const int x=std::clamp((int)(u*width),0,width-1),y=std::clamp((int)(v*height),0,height-1);
        return &rgba[((size_t)y*width+x)*4];
    }
};
struct Batch {
    uint32_t first=0,count=0;
    int image=-1,part=0;        // -1: plain colour, -2: a picture that does not matter for the shape
    bool cutout=false,reflection=false,doubleSided=false;
    bool glass=false;           // either layer of a window
    int source=-1;              // a new piece in the material of this batch
    bool changed=false;
};
struct Part { std::string name; Vec position; };
struct Mesh { std::vector<Point> points; std::vector<float> normals; std::vector<uint32_t> indices; };

namespace detail {

constexpr double pi=3.14159265358979323846;
constexpr int fine=4;           // each edge of the bodywork becomes four
constexpr int turned=40;        // sides of a tyre
constexpr double soft=.29;      // 0 leaves the bodywork flat, about .5 follows its normals
constexpr double stiffGlass=60,stiffMetal=1.5;     // of the sheets that make the sides
constexpr double wheelIn=.875;  // the original tyres stand out of the wings
constexpr double tyre=103;      // radius of the original wheel

using Key=std::array<int,3>;
inline Key key(const Point &p){return {(int)std::lround(p.x),(int)std::lround(p.y),(int)std::lround(p.z)};}
inline Vec at(const Point &p){return {p.x,p.y,p.z};}
inline double smooth(double t){t=std::clamp(t,0.,1.);return t*t*(3-2*t);}
inline Point point(const Vec &p,double u,double v,double r,double g,double b){
    return {(float)p[0],(float)p[1],(float)p[2],(float)u,(float)v,(float)r,(float)g,(float)b,1};
}

// A smooth sheet through places that are only about right, as a thin plate of steel
// would bend: x over y and z. The stiffer it is, the flatter it gets.
class Sheet {
public:
    struct Pin { double y,z,x,hold; };
    Sheet()=default;
    Sheet(const std::vector<Pin> &pins,double stiff):pins(pins){
        const size_t n=pins.size(),all=n+3;
        std::vector<std::vector<double>> m(all,std::vector<double>(all+1,0));
        for(size_t r=0;r<n;r++){
            for(size_t c=0;c<n;c++)m[r][c]=bend(pins[r].y-pins[c].y,pins[r].z-pins[c].z);
            m[r][r]+=stiff/pins[r].hold;
            const double plane[3]={1,pins[r].y/scale,pins[r].z/scale};
            for(size_t c=0;c<3;c++)m[r][n+c]=m[n+c][r]=plane[c];
            m[r][all]=pins[r].x;
        }
        for(size_t c=0;c<all;c++){
            size_t best=c;for(size_t r=c+1;r<all;r++)if(std::fabs(m[r][c])>std::fabs(m[best][c]))best=r;
            std::swap(m[c],m[best]);
            if(std::fabs(m[c][c])<1e-9){pull.clear();return;}
            for(size_t r=0;r<all;r++)if(r!=c && m[r][c]!=0){const double k=m[r][c]/m[c][c];for(size_t d=c;d<=all;d++)m[r][d]-=k*m[c][d];}
        }
        for(size_t c=0;c<all;c++)pull.push_back(m[c][all]/m[c][c]);
    }
    explicit operator bool()const{return !pull.empty();}
    double at(double y,double z)const{
        const size_t n=pins.size();double x=pull[n]+pull[n+1]*y/scale+pull[n+2]*z/scale;
        for(size_t k=0;k<n;k++)x+=pull[k]*bend(y-pins[k].y,z-pins[k].z);
        return x;
    }
private:
    static constexpr double scale=100;
    static double bend(double y,double z){const double square=(y*y+z*z)/(scale*scale);return square>1e-12?square*std::log(square):0;}
    std::vector<Pin> pins;std::vector<double> pull;
};

struct Piece {                  // new geometry before it is part of the mesh
    std::vector<Point> points;std::vector<float> normals;std::vector<uint32_t> indices;
    void triangle(uint32_t a,uint32_t b,uint32_t c){indices.insert(indices.end(),{a,b,c});}
    void quad(uint32_t a,uint32_t b,uint32_t c,uint32_t d,bool flip){
        if(flip){triangle(a,c,b);triangle(b,c,d);}else{triangle(a,b,c);triangle(b,d,c);}
    }
};

class Car {
public:
    Car(Mesh &mesh,std::vector<Batch> &batches,const std::vector<Part> &parts,const std::vector<Image> &images)
        :mesh(mesh),batches(batches),parts(parts),images(images){}

    bool reshape(){
        std::vector<size_t> body;
        for(size_t n=0;n<batches.size();n++)if(!wheel(batches[n]) && name(batches[n])!="fai")body.push_back(n);
        if(body.empty())return false;
        loosePieces(body);
        body.clear();
        for(size_t n=0;n<batches.size();n++)if(!wheel(batches[n]) && name(batches[n])!="fai")body.push_back(n);
        straighten(body);
        measure(body);
        for(size_t n:body)if(loose.count(n))thicken(batches[n]);else soften(batches[n]);
        for(int side:{1,-1})flanks[side>0]=flank(body,side);
        for(size_t n=0;n<batches.size();n++)if(name(batches[n]).back()=='x' && batches[n].image>=0)turnWheel(batches[n]);
        wells();
        return true;
    }

private:
    struct Side { std::set<Key> windows,flank;Sheet glass,metal; };
    struct Triangle { std::array<Point,3> corner; size_t batch; };
    struct Hit { double x,u,v;int alpha;size_t batch; };
    struct Edge { double angle,radius;Hit hit; };

    const std::string &name(const Batch &b)const{return parts.at((size_t)b.part).name;}
    bool wheel(const Batch &b)const{
        const auto &n=name(b);const std::string end=n.size()<2?n:n.substr(n.size()-2);
        return end=="li"||end=="ri"||end=="lx"||end=="rx";
    }
    template<class Each> void triangles(const Batch &b,Each each)const{
        for(uint32_t n=b.first;n+2<b.first+b.count;n+=3)
            each(std::array<uint32_t,3>{mesh.indices[n],mesh.indices[n+1],mesh.indices[n+2]});
    }
    void add(Batch &b,const Piece &piece){
        const uint32_t base=(uint32_t)mesh.points.size();
        b.first=(uint32_t)mesh.indices.size();b.count=(uint32_t)piece.indices.size();b.changed=true;
        mesh.points.insert(mesh.points.end(),piece.points.begin(),piece.points.end());
        if(piece.normals.size()==piece.points.size()*3)mesh.normals.insert(mesh.normals.end(),piece.normals.begin(),piece.normals.end());
        else mesh.normals.resize(mesh.points.size()*3,0);
        for(uint32_t i:piece.indices)mesh.indices.push_back(base+i);
    }

    // Spoilers and mud flaps do not touch the body. They are thin sheets.
    void loosePieces(const std::vector<size_t> &body){
        std::map<Key,Key> parent;
        auto root=[&](Key k){
            while(parent.at(k)!=k){parent[k]=parent.at(parent.at(k));k=parent.at(k);}
            return k;
        };
        for(size_t n:body)triangles(batches[n],[&](const auto &t){
            Key k[3];for(int c=0;c<3;c++){k[c]=key(mesh.points[t[c]]);parent.emplace(k[c],k[c]);}
            for(int c=1;c<3;c++)parent[root(k[c])]=root(k[0]);
        });
        std::map<Key,int> size;
        for(const auto &entry:parent)size[root(entry.first)]++;
        const Key main=std::max_element(size.begin(),size.end(),[](const auto &a,const auto &b){return a.second<b.second;})->first;
        for(size_t n:body){
            if(batches[n].glass)continue;
            std::vector<uint32_t> near,far;
            triangles(batches[n],[&](const auto &t){auto &to=root(key(mesh.points[t[0]]))==main?near:far;to.insert(to.end(),t.begin(),t.end());});
            if(far.empty())continue;
            if(!near.empty()){
                // One material on both. Give the loose part a batch of its own.
                std::copy(near.begin(),near.end(),mesh.indices.begin()+batches[n].first);
                std::copy(far.begin(),far.end(),mesh.indices.begin()+batches[n].first+(long)near.size());
                Batch other=batches[n];
                other.first+=(uint32_t)near.size();other.count=(uint32_t)far.size();other.changed=true;
                if(other.source<0)other.source=(int)n;
                batches[n].count=(uint32_t)near.size();batches[n].changed=true;
                loose.insert(batches.size());batches.push_back(other);
            }else loose.insert(n);
        }
    }

    // Seen from the side, every line of the pictures is straight. From anywhere else
    // it bent wherever two of the few large triangles met. So each side becomes two
    // smooth sheets, a nearly flat one for its windows and one for the metal below.
    enum class Kind { Other,Glass,Metal };
    Kind kind(const Batch &b,const Vec &normal)const{
        if(std::fabs(normal[0])<.45)return Kind::Other;
        return b.glass?Kind::Glass:b.cutout && b.image>=0?Kind::Metal:Kind::Other;
    }
    static Vec facing(const Vec (&p)[3]){const Vec n=cross(p[1]-p[0],p[2]-p[0]);return n*(1/std::max(length(n),1e-9));}
    void straighten(const std::vector<size_t> &body){
        std::map<Key,Vec> place;
        for(size_t n:body)if(!loose.count(n))triangles(batches[n],[&](const auto &t){
            const Vec p[3]={at(mesh.points[t[0]]),at(mesh.points[t[1]]),at(mesh.points[t[2]])};
            const Kind what=kind(batches[n],facing(p));if(what==Kind::Other)return;
            Side &side=sides[p[0][0]+p[1][0]+p[2][0]>0];
            for(int c=0;c<3;c++){const Key k=key(mesh.points[t[c]]);(what==Kind::Glass?side.windows:side.flank).insert(k);place[k]=p[c];}
        });
        std::map<Key,float> moved;
        for(Side &side:sides){
            std::vector<Sheet::Pin> pins;
            for(const Key &k:side.windows){const Vec &p=place[k];pins.push_back({p[1],p[2],p[0],1});}
            if(pins.size()>3)side.glass=Sheet(pins,stiffGlass);
            if(side.glass)for(const Key &k:side.windows)moved[k]=(float)side.glass.at(place[k][1],place[k][2]);
            pins.clear();
            // The metal has to meet the windows where they are now.
            for(const Key &k:side.flank){const auto now=moved.find(k);const Vec &p=place[k];pins.push_back({p[1],p[2],now==moved.end()?p[0]:now->second,now==moved.end()?1.:30.});}
            if(pins.size()>3)side.metal=Sheet(pins,stiffMetal);
            if(side.metal)for(const Key &k:side.flank)if(!moved.count(k))moved[k]=(float)side.metal.at(place[k][1],place[k][2]);
        }
        std::set<uint32_t> points;
        for(size_t n:body)if(!loose.count(n))triangles(batches[n],[&](const auto &t){points.insert(t.begin(),t.end());});
        for(uint32_t n:points)if(const auto now=moved.find(key(mesh.points[n]));now!=moved.end())mesh.points[n].x=now->second;
        // The corners go by their new places from here on.
        for(Side &side:sides)for(auto *corners:{&side.windows,&side.flank}){
            std::set<Key> now;
            for(const Key &k:*corners){Point p{};const Vec &old=place[k];p.x=moved.count(k)?moved[k]:(float)old[0];p.y=(float)old[1];p.z=(float)old[2];now.insert(key(p));}
            *corners=std::move(now);
        }
    }

    // One normal per corner of the bodywork, and how far it may give way.
    void measure(const std::vector<size_t> &body){
        std::set<std::array<Key,3>> faces;
        std::map<std::pair<Key,Key>,int> edges;
        std::map<Key,std::vector<Vec>> around;
        for(size_t n:body){
            if(batches[n].reflection)continue;
            triangles(batches[n],[&](const auto &t){
                Vec p[3];Key k[3];
                for(int c=0;c<3;c++){p[c]=at(mesh.points[t[c]]);k[c]=key(mesh.points[t[c]]);}
                std::array<Key,3> face={k[0],k[1],k[2]};std::sort(face.begin(),face.end());
                if(face[0]==face[1] || face[1]==face[2] || faces.count(face))return;
                faces.insert(face);
                Vec normal=cross(p[1]-p[0],p[2]-p[0]);const double l=length(normal);
                if(l<1)return;
                normal=normal*(1/l);
                for(int c=0;c<3;c++){
                    const Vec a=p[(c+1)%3]-p[c],b=p[(c+2)%3]-p[c];
                    const double angle=std::acos(std::clamp(dot(a,b)/length(a)/length(b),-1.,1.));
                    auto known=corner.emplace(k[c],Vec{0,0,0}).first;
                    known->second=known->second+normal*angle;
                    around[k[c]].push_back(normal);
                    edges[std::minmax(k[c],k[(c+1)%3])]++;
                }
            });
        }
        for(auto &entry:corner){const double l=length(entry.second);entry.second=entry.second*(1/std::max(l,1e-9));}
        for(const auto &entry:around){
            double bend=1;for(const Vec &n:entry.second)bend=std::min(bend,dot(n,corner[entry.first]));
            // Hard folds of the original stay visible.
            give[entry.first]=1-.72*smooth((std::acos(std::clamp(bend,-1.,1.))*180/pi-24)/30);
        }
        for(const auto &entry:edges)if(entry.second==1)give[entry.first.first]=give[entry.first.second]=0;
        // The tail stays as angular as it is.
        for(size_t n:body)if(name(batches[n])=="rauto")triangles(batches[n],[&](const auto &t){for(uint32_t i:t)give[key(mesh.points[i])]=0;});
    }

    // One triangle of the bodywork and where each of its points goes.
    struct Face {
        Vec p[3],n[3];double a[3];Key k[3];
        Kind what=Kind::Other;const Side *side=nullptr;
        using Weights=std::array<double,3>;

        // Phong tessellation: points move towards the planes of the corners.
        Vec soft(const Weights &w)const{
            const Vec flat=p[0]*w[0]+p[1]*w[1]+p[2]*w[2];Vec push={0,0,0};
            for(int c=0;c<3;c++)push=push-n[c]*(w[c]*dot(flat-p[c],n[c]));
            return flat+push*(a[0]*w[0]+a[1]*w[1]+a[2]*w[2]);
        }
        Vec on(const Sheet &sheet,const Weights &w)const{
            Vec flat=p[0]*w[0]+p[1]*w[1]+p[2]*w[2];
            flat[0]=sheet.at(flat[1],flat[2]);
            for(int c=0;c<3;c++)flat[0]+=w[c]*(p[c][0]-sheet.at(p[c][1],p[c][2]));
            return flat;
        }
        Vec inside(const Weights &w)const{return what==Kind::Glass?on(side->glass,w):what==Kind::Metal?on(side->metal,w):soft(w);}
        // Two triangles meet at an edge. Its corners alone decide how it runs.
        Vec edge(int c,const Weights &w)const{
            const Key &one=k[(c+1)%3],&two=k[(c+2)%3];
            if(side->glass && side->windows.count(one) && side->windows.count(two))return on(side->glass,w);
            if(side->metal && side->flank.count(one) && side->flank.count(two))return on(side->metal,w);
            return soft(w);
        }
        Vec at(const Weights &w)const{
            Vec q=inside(w);
            for(int c=0;c<3;c++){
                const double along=w[(c+1)%3]+w[(c+2)%3];if(along<1e-9)continue;
                Weights beside;beside[c]=0;beside[(c+1)%3]=w[(c+1)%3]/along;beside[(c+2)%3]=w[(c+2)%3]/along;
                q=q+(edge(c,beside)-inside(beside))*(along*along);
            }
            return q;
        }
    };
    void soften(Batch &b){
        Piece piece;
        std::vector<Face::Weights> weight;std::map<std::pair<int,int>,uint32_t> place;
        for(int i=0;i<=fine;i++)for(int j=0;i+j<=fine;j++){place[{i,j}]=(uint32_t)weight.size();weight.push_back({1-(i+j)/(double)fine,i/(double)fine,j/(double)fine});}
        triangles(b,[&](const auto &t){
            Face face;
            for(int c=0;c<3;c++){
                face.p[c]=at(mesh.points[t[c]]);face.k[c]=key(mesh.points[t[c]]);
                auto normal=corner.find(face.k[c]);face.n[c]=normal==corner.end()?Vec{0,0,0}:normal->second;
                auto strength=give.find(face.k[c]);face.a[c]=soft*(strength==give.end()?0:strength->second);
            }
            face.side=&sides[face.p[0][0]+face.p[1][0]+face.p[2][0]>0];
            face.what=kind(b,facing(face.p));
            if((face.what==Kind::Glass && !face.side->glass) || (face.what==Kind::Metal && !face.side->metal))face.what=Kind::Other;
            const uint32_t base=(uint32_t)piece.points.size();
            for(const auto &w:weight){
                const Vec moved=face.at(w);
                float mixed[9]={};float normal[3]={};
                for(int c=0;c<3;c++){
                    const float *from=&mesh.points[t[c]].x;
                    for(int d=0;d<9;d++)mixed[d]+=(float)(w[c]*from[d]);
                    for(int d=0;d<3;d++)normal[d]+=(float)(w[c]*mesh.normals[t[c]*3+d]);
                }
                for(int d=0;d<3;d++)mixed[d]=(float)moved[d];
                if(face.what==Kind::Glass){     // a flat window shows its surroundings without a bend
                    const Sheet &sheet=face.side->glass;const double y=moved[1],z=moved[2];
                    Vec out={1,(sheet.at(y-5,z)-sheet.at(y+5,z))/10,(sheet.at(y,z-5)-sheet.at(y,z+5))/10};
                    out=out*((out[0]*normal[0]+out[1]*normal[1]+out[2]*normal[2]<0?-1:1)/length(out));
                    for(int d=0;d<3;d++)normal[d]=(float)out[d];
                }
                Point q;std::memcpy(&q,mixed,sizeof q);
                piece.points.push_back(q);piece.normals.insert(piece.normals.end(),normal,normal+3);
            }
            for(int i=0;i<fine;i++)for(int j=0;i+j<fine;j++){
                piece.triangle(base+place[{i,j}],base+place[{i+1,j}],base+place[{i,j+1}]);
                if(i+j<fine-1)piece.triangle(base+place[{i+1,j}],base+place[{i+1,j+1}],base+place[{i,j+1}]);
            }
        });
        add(b,piece);
    }

    // The original has thin sheets as two faces. Move them apart and close the rim.
    void thicken(Batch &b){
        struct Sheet { std::array<Point,3> corner;Vec normal; };
        std::vector<Sheet> sheets;double top=-1e9;
        triangles(b,[&](const auto &t){
            Sheet s;for(int c=0;c<3;c++){s.corner[c]=mesh.points[t[c]];top=std::max(top,(double)s.corner[c].y);}
            s.normal=cross(at(s.corner[1])-at(s.corner[0]),at(s.corner[2])-at(s.corner[0]));
            s.normal=s.normal*(1/std::max(length(s.normal),1e-9));sheets.push_back(s);
        });
        const bool flap=top<130;const double thick=flap?5:8;
        auto shifted=[](Point p,const Vec &by){p.x+=(float)by[0];p.y+=(float)by[1];p.z+=(float)by[2];return p;};
        auto shaded=[](Point p,float k){p.r*=k;p.g*=k;p.b*=k;return p;};
        Piece piece;
        for(const auto &s:sheets){
            const uint32_t base=(uint32_t)piece.points.size();
            for(const auto &p:s.corner)piece.points.push_back(shifted(p,s.normal*(thick/2)));
            piece.triangle(base,base+1,base+2);
            if(flap){       // its back is plain rubber
                for(const auto &p:s.corner){Point q=shaded(shifted(p,s.normal*(-thick/2)),.35f);q.u=.04f;q.v=.97f;piece.points.push_back(q);}
                piece.triangle(base+3,base+5,base+4);
            }
        }
        std::map<std::pair<Key,Key>,std::vector<std::pair<size_t,int>>> edges;
        for(size_t n=0;n<sheets.size();n++)for(int c=0;c<3;c++)
            edges[std::minmax(key(sheets[n].corner[c]),key(sheets[n].corner[(c+1)%3]))].push_back({n,c});
        for(const auto &entry:edges){
            const auto &faces=entry.second;
            if(faces.size()>1){
                const Vec sum=sheets[faces[0].first].normal+sheets[faces[1].first].normal;
                if(faces.size()!=2 || std::max({std::fabs(sum[0]),std::fabs(sum[1]),std::fabs(sum[2])})>.02)continue;
            }
            const auto &s=sheets[faces[0].first];
            const Point a=shaded(s.corner[faces[0].second],.6f),c=shaded(s.corner[(faces[0].second+1)%3],.6f);
            const uint32_t base=(uint32_t)piece.points.size();
            for(double side:{.5,-.5})for(const Point &p:{a,c})piece.points.push_back(shifted(p,s.normal*(side*thick)));
            piece.quad(base,base+1,base+2,base+3,true);piece.quad(base,base+1,base+2,base+3,false);
        }
        add(b,piece);
        // Flaps are painted with the wheels, so that the far one stays behind them.
        if(flap)for(size_t n=0;n<parts.size();n++)if(parts[n].name=="fai")b.part=(int)n;
    }

    // Turn a profile of (distance from the axle's end, radius, extra) round the x axis.
    template<class Make> static void lathe(Piece &piece,const std::vector<std::array<double,3>> &profile,int side,Make make){
        const uint32_t rows=(uint32_t)profile.size(),base=(uint32_t)piece.points.size();
        for(int n=0;n<=turned;n++){
            const double a=2*pi*n/turned,c=std::cos(a),s=std::sin(a);
            for(const auto &row:profile)piece.points.push_back(make(row,c,s));
        }
        for(uint32_t n=0;n<(uint32_t)turned;n++)for(uint32_t j=0;j+1<rows;j++)
            piece.quad(base+n*rows+j,base+n*rows+j+1,base+(n+1)*rows+j,base+(n+1)*rows+j+1,side>0);
    }

    void turnWheel(Batch &b){
        double sx=0,ax=0,radius=0,n=0;double m[3][4]={},w[3][4]={};
        triangles(b,[&](const auto &t){for(uint32_t i:t){
            const Point &p=mesh.points[i];sx+=p.x;ax+=std::fabs(p.x);radius=std::max({radius,std::fabs((double)p.y),std::fabs((double)p.z)});n++;
            // Least squares: where the picture lies on the flat disc.
            const double row[3]={p.y,p.z,1};
            for(int r=0;r<3;r++){for(int c=0;c<3;c++){m[r][c]+=row[r]*row[c];w[r][c]+=row[r]*row[c];}m[r][3]+=row[r]*p.u;w[r][3]+=row[r]*p.v;}
        }});
        if(n<3 || radius<20 || ax/n<20)return;
        double pu[3],pv[3];if(!solve(m,pu) || !solve(w,pv))return;
        const int side=sx>0?1:-1;const double k=wheelIn*(ax/n)/80,f=radius/tyre;
        // Shoulder, side wall, bead, the step down to the rim, its hollow and the hub.
        static const std::vector<std::array<double,3>> face={{62,102.4,101.8},{67.5,100.4,99.5},{71.5,94,93.5},{73,86,86},{71,78.4,78.4},{72.4,75.4,75.4},
            {69,73,73},{59,69,69.5},{55,62.5,64},{59.5,44,44},{62.5,29.5,29.5},{66,27,28},{67,11,11},{67,.01,.01}};
        Piece piece;
        lathe(piece,face,side,[&](const std::array<double,3> &row,double c,double s){
            const double y=row[2]*f*c,z=row[2]*f*s;
            return point({side*row[0]*k,row[1]*f*c,row[1]*f*s},pu[0]*y+pu[1]*z+pu[2],pv[0]*y+pv[1]*z+pv[2],1,1,1);
        });
        // The rubber of the barrel has the colour that the picture shows at its edge.
        const Image &image=images.at((size_t)b.image);double sum[3]={},texels=0;
        for(int y=0;y<image.height;y++)for(int x=0;x<image.width;x++){
            const double r=std::hypot((y+.5)/image.height*2-1,(x+.5)/image.width*2-1);
            const uint8_t *p=&image.rgba[((size_t)y*image.width+x)*4];
            if(r>.82 && r<.93 && p[3]>127){for(int c=0;c<3;c++)sum[c]+=p[c]/255.;texels++;}
        }
        if(texels<1)return;
        add(b,piece);
        std::string mate=name(b);mate.back()='i';if(mate[0]=='b')mate[0]='r';
        for(auto &other:batches)if(name(other)==mate){
            static const std::vector<std::array<double,3>> barrel={{62,102.4,1.},{59,103,.92},{41.25,103,.92},{40.25,100.5,.45},{37.25,100.5,.45},{36.25,103,.92},
                {25.75,103,.92},{24.75,100.5,.45},{21.75,100.5,.45},{20.75,103,.92},{9,103,.92},{3,98,.8},{0,88,.6},{4,70,.3},{4,.01,.2}};
            Piece rubber;
            lathe(rubber,barrel,side,[&](const std::array<double,3> &row,double c,double s){
                return point({side*row[0]*k,row[1]*f*c,row[1]*f*s},0,0,row[2]*sum[0]/texels,row[2]*sum[1]/texels,row[2]*sum[2]/texels);
            });
            add(other,rubber);other.doubleSided=true;
            break;
        }
    }
    static bool solve(double (&m)[3][4],double (&x)[3]){
        for(int c=0;c<3;c++){
            int best=c;for(int r=c+1;r<3;r++)if(std::fabs(m[r][c])>std::fabs(m[best][c]))best=r;
            if(std::fabs(m[best][c])<1e-6)return false;
            std::swap_ranges(m[c],m[c]+4,m[best]);
            for(int r=0;r<3;r++)if(r!=c){const double k=m[r][c]/m[c][c];for(int d=c;d<4;d++)m[r][d]-=k*m[c][d];}
        }
        for(int c=0;c<3;c++)x[c]=m[c][3]/m[c][c];
        return true;
    }

    // ---- wheel wells and arches
    // The side textures cut the openings for the wheels out of the flank.
    std::vector<Triangle> flank(const std::vector<size_t> &body,int side)const{
        std::vector<Triangle> result;
        for(size_t n:body)if(batches[n].cutout && batches[n].image>=0 && !loose.count(n))triangles(batches[n],[&](const auto &t){
            Triangle f;f.batch=n;double x=0;for(int c=0;c<3;c++){f.corner[c]=mesh.points[t[c]];x+=f.corner[c].x;}
            if(side*x>0)result.push_back(f);
        });
        return result;
    }
    bool look(int side,double z,double y,Hit &hit)const{
        bool found=false;
        for(const auto &f:flanks[side>0]){
            const auto &q=f.corner;
            if(z<std::min({q[0].z,q[1].z,q[2].z})-1 || z>std::max({q[0].z,q[1].z,q[2].z})+1)continue;
            const double det=((double)q[1].y-q[2].y)*((double)q[0].z-q[2].z)+((double)q[2].z-q[1].z)*((double)q[0].y-q[2].y);
            if(std::fabs(det)<1e-6)continue;
            const double a=((q[1].y-q[2].y)*(z-q[2].z)+(q[2].z-q[1].z)*(y-q[2].y))/det,b=((q[2].y-q[0].y)*(z-q[2].z)+(q[0].z-q[2].z)*(y-q[2].y))/det,c=1-a-b;
            if(std::min({a,b,c})<-1e-3)continue;
            const double x=a*q[0].x+b*q[1].x+c*q[2].x,u=a*q[0].u+b*q[1].u+c*q[2].u,v=a*q[0].v+b*q[1].v+c*q[2].v;
            if(!found || std::fabs(x)>std::fabs(hit.x)){hit={x,u,v,images.at((size_t)batches[f.batch].image).at(u,v)[3],f.batch};found=true;}
        }
        return found;
    }
    // From the axle outwards in every direction: the first place with bodywork.
    std::vector<Edge> arch(int side,double z,double y)const{
        std::vector<Edge> best,run;
        for(int degree=-30;degree<=210;degree+=6){
            const double c=std::cos(degree*pi/180),s=std::sin(degree*pi/180);bool found=false;
            for(double r=tyre*.80;r<tyre*1.75;r+=1.5){
                Hit hit;
                if(look(side,z+c*r,y+s*r,hit) && hit.alpha>127){run.push_back({(double)degree,r,hit});found=true;break;}
            }
            if(!found || degree==210){if(run.size()>best.size())best=run;run.clear();}
        }
        if(best.size()<8)return {};
        // The edge of the picture has steps. The sheet metal has none.
        const auto rough=best;const int n=(int)rough.size();const double kernel[5]={1/9.,2/9.,3/9.,2/9.,1/9.};
        for(int i=0;i<n;i++){best[(size_t)i].radius=0;for(int j=-2;j<=2;j++)best[(size_t)i].radius+=kernel[j+2]*rough[(size_t)std::clamp(i+j,0,n-1)].radius;}
        return best;
    }
    void wells(){
        Piece inside;std::vector<Batch> lips;
        for(size_t slot=0;slot<parts.size();slot++){
            if(parts[slot].name.empty() || parts[slot].name.back()!='x')continue;
            const Vec axle=parts[slot].position;const int side=axle[0]>0?1:-1;
            const auto edge=arch(side,axle[2],axle[1]);
            if(edge.empty())continue;
            auto place=[&](double x,double c,double s,double r){return Vec{x,axle[1]+s*r,axle[2]+c*r};};
            auto dark=[&](const Vec &p,double shade){inside.points.push_back(point(p,0,0,shade,shade*.97,shade*.94));};
            const uint32_t start=(uint32_t)inside.points.size(),count=(uint32_t)edge.size();
            std::map<size_t,Piece> strips;std::vector<Point> last;size_t lastBatch=0;
            for(uint32_t j=0;j<count;j++){
                const auto &e=edge[j];const double c=std::cos(e.angle*pi/180),s=std::sin(e.angle*pi/180),r=e.radius;
                Hit skin;if(!look(side,axle[2]+c*(r+3),axle[1]+s*(r+3),skin))skin=e.hit;
                dark(place(skin.x-side*2,c,s,r+3),.10);
                dark(place(skin.x-side*34,c,s,r+5),.055+.05*std::max(0.,s*.3));
                dark(place(side*120,c,s,r+5),.03);
                if(j)for(uint32_t row=0;row<2;row++)inside.quad(start+3*(j-1)+row,start+3*(j-1)+row+1,start+3*j+row,start+3*j+row+1,true);
                // A lip over the edge and back onto the wing, in the paint of the wing.
                Hit near,far;std::vector<Point> lip;
                if(look(side,axle[2]+c*(r+5),axle[1]+s*(r+5),near) && look(side,axle[2]+c*(r+15),axle[1]+s*(r+15),far)){
                    lip={point(place(near.x-side*7,c,s,r-.5),near.u,near.v,.42,.42,.42),point(place(near.x+side*5.5,c,s,r+1.5),near.u,near.v,.86,.86,.86),
                         point(place(near.x*.45+far.x*.55+side*6,c,s,r+7),(near.u+far.u)/2,(near.v+far.v)/2,1,1,1),point(place(far.x+side*.6,c,s,r+15),far.u,far.v,1,1,1)};
                    if(!last.empty()){
                        auto &strip=strips[lastBatch];const uint32_t base=(uint32_t)strip.points.size();
                        strip.points.insert(strip.points.end(),last.begin(),last.end());strip.points.insert(strip.points.end(),lip.begin(),lip.end());
                        for(uint32_t row:{1u,2u})strip.quad(base+row,base+row+1,base+4+row,base+5+row,side>0);
                    }
                }
                last=lip;lastBatch=far.batch;
            }
            // The wall behind the wheel.
            dark({side*120.,axle[1],axle[2]},.03);
            for(uint32_t j=0;j+1<count;j++)inside.triangle(start+3*count,start+3*j+2,start+3*j+5);
            for(auto &entry:strips){
                Batch lip=batches[entry.first];if(lip.source<0)lip.source=(int)entry.first;
                add(lip,entry.second);lips.push_back(lip);
            }
        }
        if(inside.points.empty())return;
        for(auto &b:batches)if(name(b)=="fai" && b.image==-1){add(b,inside);b.doubleSided=true;break;}
        batches.insert(batches.end(),lips.begin(),lips.end());
    }

    Mesh &mesh;std::vector<Batch> &batches;const std::vector<Part> &parts;const std::vector<Image> &images;
    std::set<size_t> loose;
    std::array<Side,2> sides;               // right, left
    std::map<Key,Vec> corner;std::map<Key,double> give;
    std::array<std::vector<Triangle>,2> flanks;
};

} // namespace detail

// One car. Its new points come after all others in the mesh, and pieces that
// it did not have before follow its batches. False leaves everything as it is.
inline bool reshape(Mesh &mesh,std::vector<Batch> &batches,const std::vector<Part> &parts,const std::vector<Image> &images){
    return detail::Car(mesh,batches,parts,images).reshape();
}

} // namespace RallyShape
