// SPDX-License-Identifier: GPL-3.0-only
// What a picture of a course shows, where the kernel rallyMaterial treats it in
// a way of its own. The library names the roles (Conditions/materials.py).
enum class PictureRole : uint32_t {
    None=0,Road=1,Limestone=2,Cliff=3,Brick=4,Roof=5,Eaves=6,Gate=7,Window=8,Timber=9,Forest=10,Fir=11,Elm=12,Poplar=13,
    Crowd=14,Group=15,Fan=16,Photographer=17,Lettering=18,Dust=19,Wall=20,Surface=21,Cutout=22,Shadow=23,Rubber=24,Beam=25,
};

static PictureRole pictureRole(id picture) {
    static NSDictionary<NSString *,NSNumber *> *names=@{@"road":@1,@"limestone":@2,@"cliff":@3,@"brick":@4,@"roof":@5,@"eaves":@6,@"gate":@7,
        @"window":@8,@"timber":@9,@"forest":@10,@"fir":@11,@"elm":@12,@"poplar":@13,@"crowd":@14,@"group":@15,@"fan":@16,@"photographer":@17,
        @"lettering":@18,@"wall":@20};
    id name=[picture isKindOfClass:NSDictionary.class]?picture[@"role"]:nil;
    NSNumber *role=[name isKindOfClass:NSString.class]?names[name]:nil;
    return role?(PictureRole)role.unsignedIntValue:PictureRole::None;
}
