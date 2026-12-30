#pragma once
#include <stdbool.h>
#include <stdint.h>
#pragma GCC visibility push(hidden)
// Linear stamps that read Scene3D eye rays at texture(10). They run on the
// traced plate, in stamp order. Free rects after the exposure.
typedef struct {
  float *rects;
  uint32_t count;
  float scale;
  bool reads_rays;  // an entry fetches texels, not only the texture's size
} BsPostStamps;
// Remove linear stamps from rects: draw backdrops to out, collect post stamps.
const char *bs_backplate(float *rects,uint32_t *count,unsigned w,unsigned h,float scale,float **out,
                         BsPostStamps *post);
// rays is w*h pairs of distance and transmittance, or NULL if !reads_rays.
const char *bs_post_stamps(const BsPostStamps *post,float *data,const float *rays,unsigned w,unsigned h);
const char *bs_custom(void *data,bool linear,const float *plate,unsigned w,unsigned h,float scale,const float *p);
uint64_t bs_stamps(uint8_t *data,uint64_t n,uint32_t w,uint32_t h,float scale,const float *rect,
                   uint64_t nr,uint32_t count,const float *plate);
#pragma GCC visibility pop
