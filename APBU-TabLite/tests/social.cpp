#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "../src/steam.hpp"
#include <cstring>
extern "C" __declspec(dllexport) int verify_actions(){
    constexpr Id first=76561197960265729ull;
    constexpr Id last=first+0xfffffffeull;
    int checks=0;
#define TEST(x) if(!(x))return -__LINE__;else checks++
    TEST(individual(first) && individual(last));
    TEST(!individual(first-1) && !individual(last+1));
    TEST(!steamNumber(L"INVALID"));
    TEST(!steamNumber(L"Guest 2037"));
    TEST(!steamNumber(L"257"));
    TEST(!steamNumber(L"176561197960265729"));
    TEST(steamNumber(L"STEAM:76561197960265729")==first);
    TEST(steamNumber(L"76561197960265729")==first);
    TEST(!steamNumber(L"76561197960265729 76561197960265730"));
    Person p{L"Team",first};
    TEST(friendAction(p)==Op::Add);
    TEST(std::strcmp(promptFor(friendAction(p)),"friendadd")==0);
    p.self=true;
    TEST(friendAction(p)==Op::None);
    p.self=false;
    p.steam=0;
    TEST(friendAction(p)==Op::None);
    p.steam=last;
    p.relation=2;
    TEST(friendAction(p)==Op::Accept);
    TEST(std::strcmp(promptFor(friendAction(p)),"friendrequestaccept")==0);
    for(auto i:{1,3,4,5,6}){
        p.relation=i;TEST(friendAction(p)==Op::Profile);
    }
    TEST(promptFor(Op::None)==nullptr);
    TEST(std::strcmp(promptFor(Op::Profile),"steamid")==0);
    TEST(displayName(L"Test\r\n\u202e") == L"Test   ");
    TEST(utf8(u8"名字  test")==L"名字  test");
    return checks;
}
