#pragma once
// Local X points towards the nose. Shoulder belts sit on the raised back pads.
inline void seat(Image& im,Frame f,int kind){
    const bool pilot=kind!=18;
    if(drawPart(im,pilot?cabin_asset::Crew:cabin_asset::Passenger,f))return;
    const Pixel fabric=pilot?0xab4633:0xe65e39;
    const Pixel piping=pilot?0x4b2527:0x9b3b2d;
    const Pixel frame=pilot?0x24404a:0x615866;
    const Pixel dark=0x292734,leather=0x59362e,head=0xffeee1,belt=0x3d3a48;
    const bool detail=!im.camera.planView&&im.camera.distance<1200.f;
    im.oval(f,0,0,.71f,37.5f,31,0,0x586477);
    if(!im.camera.planView){
        for(float y:{-19.f,19.f}){
            im.box(f,0,y,3,41,6,5,dark);
            im.box(f,1,y,18,8,5,30,steel);
            im.box(f,0,y,35,49,5,6,dark);
            if(detail){
                im.box(f,1,y-1,18,4,5,26,rail);
                im.box(f,0,y,5,36,4,2,steel);
            }
        }
    }
    im.pad(f,2,0,38,55,55,12,6,pilot?frame:piping);
    im.pad(f,4,0,46,53,52,10,6,piping);
    im.pad(f,5,0,49,51,36,9,6,fabric);
    Frame back=f.sub(-21,0,86).tilt(83);
    im.pad(back,0,0,0,86,55,13,7,frame);
    im.pad(back,7,0,6,68,52,8,6,piping);
    for(float y:{-22.f,22.f}){
        im.pad(f,5,y,49,51,8,8,3,pilot?leather:fabric);
        im.pad(back,9,y,9,65,9,11,4,pilot?leather:fabric);
    }
    if(!im.camera.planView){
        if(detail)for(int i=0;i<3;++i)im.pad(back,-12+21.f*i,0,10,20,34,8,4,fabric);
        else im.pad(back,7,0,10,60,34,7,5,fabric);
        im.pad(back,-3,0,-7,31,43,3,4,pilot?0x32606a:0xddd0ca);
        im.box(back,-17,0,-9,3,11,2,steel);
        im.box(back,22,0,-7,16,42,3,dark);
        if(detail){
            im.box(back,19,0,-9,9,36,1,0xbd8664);
            im.box(back,17,0,-10,4,28,1,0xf7e3ca);
            im.box(back,-3,0,-9,4,23,1,pilot?0x8c9997:0xe9dfda);
        }
    }
    if(pilot){
        im.pad(back,-33,0,0,20,59,16,5,frame);
        im.pad(back,-42,0,0,6,64,17,3,leather);
        im.box(back,-44,0,3,2,57,4,0xb57f50);
        for(float side:{-1.f,1.f}){
            float y=side*12;
            im.pad(back,-29,y,10,8,8,6,2,dark);
            im.box(back,-29,y,14,3,6,2,rail);
            im.box(back,4,y,15,62,4,2,belt);
            im.box(f,3,y,54,44,4,2,belt);
            im.box(f,9,y,55,4,6,2,rail);
            im.box(f,5,y*.5f,54,4,13,2,belt);
            if(detail)im.box(back,3,y-side*1.7f,16,62,.5f,.5f,rail);
        }
        im.pad(f,5,0,55,7,8,3,1,0xaba5ac);
        im.box(f,5,0,57,4,5,1,0x712322);
    }else{
        im.pad(back,-25,0,2,6,56,18,3,piping);
        im.pad(back,-33,0,3,16,56,19,6,head);
        im.pad(back,-33,0,12,13,34,4,2,0xf3ebec);
        im.box(back,-33,23,13,4,5,1,0x398387);
        im.pad(back,-34,0,-7,11,29,2,2,0xdfd3cf);
    }
    for(float side:{-1.f,1.f}){
        float y=side*28;
        im.pad(f,0,y,46,51,7,23,4,pilot?frame:0xd6c9ce);
        im.box(f,1,y,61,10,5,14,pilot?dark:alloy);
        im.pad(f,2,y,68,43,8,6,3,dark);
        if(detail){
            im.box(f,13,y+side*3.6f,45,18,1,2,pilot?leather:piping);
            im.box(f,-5,y+side*3.6f,49,3,1,3,rail);
            im.box(f,3,y,71,36,5,.5f,0x484250);
        }
    }
}
// The long horizontal shaft extends forwards from the two hand grips.
inline void yoke(Image& im,Frame f,float length,float z,float nose){
    constexpr Pixel graphite=0x393442,hub=0x57505b,grip=0xcc8440;
    const float start=nose+4.f;
    f.y=f.y*(length>90?1.f:.78f);
    auto shaft=f.sub((start+length)*.5f,0,z-5.f);
    shaft.x=shaft.x*((length-start+6.f)/65.f);
    if(drawPart(im,cabin_asset::Yoke,shaft))return;
    if(im.camera.planView){
        im.box(f,(start+length)/2,0,z,length-start,7,6,graphite);
        im.box(f,start,0,z,8,35,7,graphite);
        im.box(f,start+10,0,z+1,4,9,8,0xf9ecce);
        for(float sign:{-1.f,1.f}){
            im.pad(f,start-2,16*sign,z+3,13,7,9,3,grip);
            im.box(f,start-3,16*sign,z+8,6,5,1,0xf5d292);
        }
        return;
    }
    auto axis=f.sub(start,0,z).tilt(90);
    im.oval(axis,0,0,0,3.6f,3.6f,length-start,graphite);
    im.oval(axis,0,0,-4,6.2f,6.2f,10,hub);
    im.oval(axis,0,0,6,4.1f,4.1f,2,0xf4d5af);
    im.oval(axis,0,0,8,4.1f,4.1f,1,0xde5a31);
    im.oval(axis,0,0,length-start,3.6f,3.6f,1,hub);
    im.pad(f,start,0,z,6,33,5,2,graphite);
    for(float side:{-1.f,1.f}){
        auto handle=f.sub(start,side*16,z-2).tilt(-17);
        im.oval(handle,0,0,0,3.6f,3.6f,5,graphite);
        im.oval(handle,0,0,5,3,3,15,grip);
        im.oval(handle,0,0,19,3.2f,3.2f,1.6f,0x844326);
        im.oval(handle,0,0,20.6f,2.6f,2.6f,1,0xf1e1c5);
    }
}
