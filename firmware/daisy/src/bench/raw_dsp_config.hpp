#pragma once

#ifndef WAVEX_RAW_DSP_BENCH
#define WAVEX_RAW_DSP_BENCH 0
#endif
#ifndef WAVEX_RAW_DSP_DETAIL
#define WAVEX_RAW_DSP_DETAIL 0
#endif
#ifndef WAVEX_RAW_DSP_OUTPUT_PROBE
#define WAVEX_RAW_DSP_OUTPUT_PROBE 0
#endif
#ifndef WAVEX_RAW_DSP_CONTROL_HZ
#define WAVEX_RAW_DSP_CONTROL_HZ 1000
#endif

#if (WAVEX_RAW_DSP_DETAIL || WAVEX_RAW_DSP_OUTPUT_PROBE) && !WAVEX_RAW_DSP_BENCH
#error "Raw DSP detail/output probe requires the isolated bench image"
#endif
