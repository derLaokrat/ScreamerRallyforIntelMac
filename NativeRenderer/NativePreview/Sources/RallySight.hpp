// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>

// What is in front of an eye. toScreen has four columns of four numbers, for places
// relative to the eye, as the card gets them. Nothing of the system here.
class RallySight {
    float sides[5][4];                          // the four sides of the view, and the plane of the eye
public:
    explicit RallySight(const float (&toScreen)[16]) {
        for(int n=0;n<4;n++){
            const float x=toScreen[4*n],y=toScreen[4*n+1],w=toScreen[4*n+3];
            sides[0][n]=w+x;sides[1][n]=w-x;sides[2][n]=w+y;sides[3][n]=w-y;sides[4][n]=w;
        }
        for(auto &side:sides){
            const float length=std::sqrt(side[0]*side[0]+side[1]*side[1]+side[2]*side[2]);
            if(length>0)for(float &value:side)value/=length;
        }
    }
    // Whether it can see something of a ball there.
    bool sees(float x,float y,float z,float radius)const {
        for(const auto &side:sides)if(side[0]*x+side[1]*y+side[2]*z+side[3]<-radius)return false;
        return true;
    }
};
