// The one translation unit that holds the miniaudio implementation. Everything else includes miniaudio.h without it.
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio/miniaudio.h"
