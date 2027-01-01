#pragma once
#include <windows.h>
#include <string>
#include <string_view>
#include <cstring>

namespace roomnames {
// TJHOST_s in 27809580 widens each signed UTF-8 byte as its own TCHAR.
// Decode only the exact reversible representation. Never interpret normal
// CJK, Latin, half-width text or damaged/truncated sequences as a code page.
inline bool decode(std::wstring_view raw, wchar_t* out, int cap, int& result) noexcept {
    if(raw.empty() || raw.size()>1024 || cap<2)return false;
    char bytes[1024];
    bool high=false;
    for(size_t i=0;i<raw.size();++i) {
        const auto ch=raw[i];
        if(!ch || (ch>127 && ch<0xff80))return false;
        if(ch>=0xff80)high=true;
        bytes[i]=static_cast<char>(ch&255);
    }
    if(!high)return false;
    result=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes,int(raw.size()),out,cap-1);
    if(result<=0 || size_t(result)>=raw.size())return false;
    out[result]=0;
    return true;
}
inline void clean(wchar_t* text,size_t n) noexcept {
    for(size_t i=0;i<n;++i){
        const auto c=text[i];
        if(c<32 || c==0x061c || c==0x200e || c==0x200f || (c>=0x7f && c<0xa0) || (c>=0x2028 && c<=0x202e) ||
           (c>=0x2066 && c<=0x2069))text[i]=L' ';
    }
}
inline std::wstring normalize(std::wstring w){
    wchar_t decoded[1025];int n=0;
    if(decode(w,decoded,1025,n))w.assign(decoded,n);
    clean(w.data(),w.size());
    return w;
}
using Print=void*(*)(void*,const wchar_t*,...);
inline Print format=nullptr;
inline void* row(void* target,const wchar_t* fmt,const wchar_t* name) noexcept {
    wchar_t temp[1025];int length=0;
    if(name){
        size_t n=wcsnlen(name,1025);
        if(n<=1024){
            if(!decode({name,n},temp,1025,length)){
                length=int(n);std::memcpy(temp,name,(n+1)*sizeof(wchar_t));
            }
            clean(temp,length);name=temp;
        }
    }
    // Only a temporary name for this Slate label. Preserve the locale's
    // format string, raw host name, owning Steam ID and session ordering.
    return format(target,fmt,name);
}
}
