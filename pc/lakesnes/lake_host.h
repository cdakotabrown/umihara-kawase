/* Stand-in for LakeSnes's Snes struct: its APU only needs to know PAL vs NTSC (dsp_getSamples). */
#ifndef LAKE_HOST_H
#define LAKE_HOST_H
#include <stdbool.h>
typedef struct LakeHost { bool palTiming; } LakeHost;
#endif
