#pragma once
#include "mirror_seats.hpp"
inline void seatAction(int id){
    if(!validFile)return;
    finishStroke();
    if(id==PaintMode){preview::paintMode=!preview::paintMode;refresh();return;}
    auto prior=model;
    if(id==DeleteSeat){
        if(chosen<0||chosen>=int(model.seats.size()))return;
        model.seats.erase(model.seats.begin()+chosen);model.custom=true;
        chosen=-1;rise=0;seatPercent=100;savePlan(prior);
    }else if(id==Smaller||id==Larger){
        auto* object=positionTarget();
        if(boxMode&&selection.empty())return;
        int old=object?object->scalePercent:seatPercent;
        int value=std::clamp(old+(id==Smaller?-5:5),chosen<=-2?80:65,chosen<=-2?105:125);
        if(!object)seatPercent=value;
        else if(value!=old){
            if(boxMode){
                for(int i:selection)model.seats[i].scalePercent=value;
            }else object->scalePercent=value;
            model.custom=true;savePlan(prior);
        }
    }
    refresh();
}
