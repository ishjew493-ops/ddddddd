/* Minimal Opus build config (floating point, plain C, no SIMD) */
#ifndef B16_OPUS_CONFIG_H
#define B16_OPUS_CONFIG_H
#define USE_ALLOCA 1
#define OPUS_BUILD 1
#define PACKAGE_VERSION "1.3.1"
#ifndef __cplusplus
#define inline __inline
#endif
#endif
