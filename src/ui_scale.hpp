#pragma once

#include <windows.h>
#include <algorithm>

namespace sy {

// The DIB, drawing code and hit boxes share one logical coordinate space.
// The process is system-DPI aware. Respect that preference unless it would
// squeeze the client below the layout's tested minimum.
struct UiScale {
    int width{}, height{};
    int client_width{}, client_height{};
    int system_percent{system_scale()};
    int preferred{system_percent};

    static int system_scale() {
        HDC dc=GetDC(nullptr);
        if(!dc)return 100;
        const int percent=MulDiv(GetDeviceCaps(dc,LOGPIXELSX),100,96);
        ReleaseDC(nullptr,dc);
        return std::clamp(percent,100,400);
    }
    int initial(int size) const {return MulDiv(size,preferred,100);}
    void resize(int physical_width,int physical_height,int min_width,int min_height) {
        client_width=physical_width;
        client_height=physical_height;
        const int factor=std::max(100,std::min({preferred,physical_width*100/min_width,physical_height*100/min_height}));
        width=MulDiv(physical_width,100,factor);
        height=MulDiv(physical_height,100,factor);
    }
    POINT logical(POINT pt) const {
        if(!client_width||!client_height)return pt;
        return {pt.x*width/client_width,pt.y*height/client_height};
    }
    bool adjust(WPARAM code) {
        switch(code) {
        case VK_OEM_PLUS: case VK_ADD: preferred=std::min(400,preferred+25);break;
        case VK_OEM_MINUS: case VK_SUBTRACT: preferred=std::max(100,preferred-25);break;
        case '0': case VK_NUMPAD0: preferred=system_percent;break;
        default:return false;
        }
        return true;
    }
    bool key(WPARAM code) {return (GetKeyState(VK_CONTROL)&0x8000)&&adjust(code);}
    void present(HDC target,HDC memory) const {
        if(width==client_width&&height==client_height){
            BitBlt(target,0,0,width,height,memory,0,0,SRCCOPY);
            return;
        }
        const int saved=SaveDC(target);
        // Keep integer pixel scaling crisp. Smooth partial pixel steps for text.
        const bool exact=width&&height&&client_width%width==0&&client_height%height==0;
        SetStretchBltMode(target,exact?COLORONCOLOR:HALFTONE);
        if(!exact)SetBrushOrgEx(target,0,0,nullptr);
        StretchBlt(target,0,0,client_width,client_height,memory,0,0,width,height,SRCCOPY);
        RestoreDC(target,saved);
    }
};
} // namespace sy
