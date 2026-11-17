#pragma once

// Thin wrapper over Tracy. With SAGE_ENABLE_TRACY off (or Tracy missing) every macro compiles to nothing.
//
//   SAGE_ZONE();            zone named after the enclosing function
//   SAGE_ZONE_N("Update");  zone with a literal name
//   SAGE_FRAME_MARK();      end of a frame
//   SAGE_THREAD_NAME("Main");
//   SAGE_MESSAGE("text");   literal message in the timeline

#if defined(TRACY_ENABLE)
    #include <tracy/Tracy.hpp>
    #define SAGE_ZONE()            ZoneScoped
    #define SAGE_ZONE_N(name)      ZoneScopedN(name)
    #define SAGE_FRAME_MARK()      FrameMark
    #define SAGE_THREAD_NAME(name) tracy::SetThreadName(name)
    #define SAGE_MESSAGE(text)     TracyMessageL(text)
#else
    #define SAGE_ZONE()
    #define SAGE_ZONE_N(name)
    #define SAGE_FRAME_MARK()
    #define SAGE_THREAD_NAME(name)
    #define SAGE_MESSAGE(text)
#endif