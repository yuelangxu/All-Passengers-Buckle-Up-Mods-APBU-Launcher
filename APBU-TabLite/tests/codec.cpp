#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "../src/names.hpp"
#include <vector>
extern "C" __declspec(dllexport) int verify_names(){
    int n=0;
    auto widen=[](const std::wstring& text) {
        char bytes[1024];
        int count=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),(int)text.size(),bytes,sizeof(bytes),nullptr,nullptr);
        std::wstring result;
        for(int i=0;i<count;i++)result.push_back(wchar_t(static_cast<signed char>(bytes[i])));
        return result;
    };
    for(const auto& input : std::vector<std::wstring>{L"在脸上",L"中文-你好",L"飛行機 123",L"한국어",L"日本語",L"ไทย",L"सहयात्री",L"اللغة",L"é Niño",L"Рейс",L"100% 🚀",L"Bjørn",L"Hồng",L"Ελληνικά",L"𠮷",L"ｶﾀｶﾅ",L"𠀀高阶",L"𓀀",L"A&B",L"𝓢𝓽𝔂𝓵𝓮",L"%n%s",L"漢🇯🇵한"}){
        if(roomnames::normalize(input)!=input || roomnames::normalize(widen(input))!=input)return -__LINE__;
        n+=2;
    }
    if(roomnames::normalize(L"￥ﾜﾨ￨ﾄﾸ￤ﾸﾊ")!=L"在脸上")return -__LINE__;
    ++n;
    for(auto s:{L"￥",L"\xffed\xffa0\xff80",L"\xffc0\xff80",L"\xff80\xff80",L"\xffe0\xff80",L"100￥",L"\xfff5\xff82\xff83\xff84",L"テスト￥ﾜﾨ"}){
        if(roomnames::normalize(s)!=s)return -__LINE__;
        ++n;
    }
    if(roomnames::normalize(widen(L"字\n\u202e123"))!=L"字  123")return -__LINE__;
    for(const auto& original:std::vector<std::wstring>{L"👩🏽‍✈️🛫",L"飛行员 / Δω #1",L"🏳️‍🌈",L"مُسافر",L"e\u0301",L"100% & <Pilot> / %x",L"✈️  空  白",L"अवि",L"한글・カナ・漢字"}) {
        if(roomnames::normalize(original)!=original || roomnames::normalize(widen(original))!=original)return -__LINE__;
        n+=2;
    }
    if(roomnames::normalize(L"a\u061c\u200e\u200f\u2066b")!=L"a    b")return -__LINE__;
    return n+2;
}
