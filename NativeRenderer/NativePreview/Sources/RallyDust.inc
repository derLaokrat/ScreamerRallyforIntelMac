// SPDX-License-Identifier: GPL-3.0-only
// The pictures of dust and snow (RallyArtwork), and their way to the card.

struct DustPictures { id<MTLTexture> clouds=nil,clods=nil; };
static DustPictures dustPictures(id<MTLCommandQueue> queue,MTKTextureLoader *loader) {
    return {pictureStack(@[@"dust-clouds.jpg"],3,2*RallyDust::clouds/3,queue,loader),pictureStack(@[@"dust-clods.png"],4,2*RallyDust::clods/4,queue,loader)};
}

// What is in the air in a picture and in the next few, while the card reads
// them, and which plants are in sight.
struct Rooms {
    static constexpr size_t views=2,step=256,size=views*(rally::Dust::most*sizeof(RallyDust::Grain)+RallyPlants::most*sizeof(RallyPlants::Place)+2*step);
    std::array<id<MTLBuffer>,4> rooms={};               // one more than pictures on their way
    size_t turn=0,used=0;

    void next(){turn=(turn+1)%rooms.size();used=0;}
    // Where these are now, or no buffer if there is no room.
    template<class T> std::pair<id<MTLBuffer>,size_t> keep(const std::vector<T> &things,id<MTLDevice> device) {
        id<MTLBuffer> __strong &room=rooms[turn];
        const size_t bytes=things.size()*sizeof(T),at=used;
        if(!room)room=[device newBufferWithLength:size options:MTLResourceStorageModeShared];
        if(!bytes || !room || at+bytes>size)return {nil,0};
        memcpy((char *)room.contents+at,things.data(),bytes);used+=(bytes+step-1)/step*step;
        return {room,at};
    }
};
