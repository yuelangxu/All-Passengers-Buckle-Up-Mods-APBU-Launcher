#pragma once
#include <filesystem>
#include <fstream>
#include <string>
namespace apbu_panel {
constexpr wchar_t filename[]=L"panel-settings.txt";
struct Settings { int limit=200, shortcut=VK_TAB; };
inline std::wstring keyName(int k) {
    if(k==VK_TAB)return L"Tab";
    if(k>=VK_F1&&k<=VK_F12)return L"F"+std::to_wstring(k-VK_F1+1);
    if(k>='A'&&k<='Z')return std::wstring(1,wchar_t(k));
    switch(k){
        case VK_INSERT:return L"Insert";
        case VK_HOME:return L"Home";
        case VK_END:return L"End";
        case VK_PRIOR:return L"Page Up";
        case VK_NEXT:return L"Page Down";
        case VK_CAPITAL:return L"Caps Lock";
        default:return {};
    }
}
inline Settings read(const std::filesystem::path& dir) {
    std::ifstream in(dir/filename);
    Settings result;
    int n=0,k=0;
    if(in>>n&&n>=1&&n<=250)result.limit=n;
    if(in>>k&&!keyName(k).empty())result.shortcut=k;
    return result;
}
}
