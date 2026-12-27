// LMAIC framework
#include <LMAIC/LMImage.h>
#include <LMAIC/LMString.h>
#ifdef USE_Json
#include <LMAIC/LMJson.h>
#endif
#ifdef USE_Async
#include <LMAIC/LMAsync.h>
#endif

#include <iostream>

#if defined(USE_Audio) && !defined(LMAIC_HAS_AUDIO)
#error "LMAIC_HAS_AUDIO is lost"
#endif
#if defined(USE_Hotkey) && !defined(LMAIC_HAS_HOTKEY)
#error "LMAIC_HAS_HOTKEY is lost"
#endif

int main() {
    bool good = LMString::lower("LUNA") == "luna" && LMImage::decode(LMImage(2, 2).encodePng()).has_value();
#ifdef USE_Json
    good = good && LMJson::parse("[1]").dump(-1) == "[1]";
#endif
#ifdef USE_Async
    LMEventLoop loop;
    good = good && LMEventLoop::current() == &loop;
#endif
    std::cout << (good ? "installed LMAIC works\n" : "installed LMAIC is broken\n");
    return good ? 0 : 1;
}
