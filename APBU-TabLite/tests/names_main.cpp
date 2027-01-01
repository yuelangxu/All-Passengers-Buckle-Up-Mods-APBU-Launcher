#include <cstdio>
extern "C" int verify_names();
extern "C" int verify_actions();
int main(){
    int n=verify_names(),k=verify_actions();
    std::printf("Names: %d, identity and actions: %d\n",n,k);
    return n<=0||k<=0;
}
