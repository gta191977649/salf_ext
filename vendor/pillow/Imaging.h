#pragma once

// Private C interface for the standalone Pillow 11.3.0 BCn encoder.
// Only RGBA input and the fields read by BcnEncode.c are used here.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;
typedef struct SasrImage
{
    const char* mode;
    int pixelsize;
    const uint8_t** image;
} *Imaging;
typedef struct SasrEncoder
{
    int state, xsize, ysize, x, y, errcode;
} *ImagingCodecState;
#define IMAGING_CODEC_END 1
#ifdef __cplusplus
extern "C"
#endif
int ImagingBcnEncode(Imaging im, ImagingCodecState state, UINT8* buf, int bytes);
