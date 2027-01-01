#pragma once
// The shared APBUTabLite module owns the roster, Steam actions, window and Tab key.
// Full supplies flight data only. Never expose a stale host summary in a guest room.
#include <cstdio>
#include <mutex>
namespace apbu {
class TabFlightSummary {
    std::mutex mu_;
    char text_[512]{};
public:
    void Update(const char* value) {
        std::lock_guard<std::mutex> guard(mu_);
        std::snprintf(text_,sizeof(text_),"%s",value?value:"");
    }
    bool Copy(char* buffer, size_t capacity) {
        if (!buffer || capacity==0) return false;
        std::lock_guard<std::mutex> guard(mu_);
        std::snprintf(buffer,capacity,"%s",text_);
        return buffer[0]!=0;
    }
};
}
