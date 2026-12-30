#include "transport.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Open Image Denoise 2.x, loaded at runtime. BLOODSHOT_DENOISE=oidn replaces
// the spatial passes, also in a film that asks for none; BLOODSHOT_OIDN_LIB
// names the shared library. Runs on CUDA.
typedef struct OIDNDeviceImpl *Device;
typedef struct OIDNFilterImpl *Filter;
typedef struct OIDNBufferImpl *Block;
enum { DeviceCuda=3, Float3=3, QualityBalanced=5, QualityHigh=6 };

#define OIDN_CALLS(X) \
  X(Device,oidnNewDevice,(int)) \
  X(void,oidnCommitDevice,(Device)) \
  X(void,oidnReleaseDevice,(Device)) \
  X(int,oidnGetDeviceError,(Device,const char **)) \
  X(Block,oidnNewBuffer,(Device,size_t)) \
  X(void,oidnReleaseBuffer,(Block)) \
  X(void,oidnWriteBuffer,(Block,size_t,size_t,const void *)) \
  X(void,oidnReadBuffer,(Block,size_t,size_t,void *)) \
  X(Filter,oidnNewFilter,(Device,const char *)) \
  X(void,oidnReleaseFilter,(Filter)) \
  X(void,oidnSetFilterImage,(Filter,const char *,Block,int,size_t,size_t,size_t,size_t,size_t)) \
  X(void,oidnSetFilterBool,(Filter,const char *,bool)) \
  X(void,oidnSetFilterInt,(Filter,const char *,int)) \
  X(void,oidnCommitFilter,(Filter)) \
  X(void,oidnExecuteFilter,(Filter))

static struct {
  pthread_mutex_t lock;
#define FIELD(type,name,args) type (*name) args;
  OIDN_CALLS(FIELD)
#undef FIELD
  const char *failed;
  Device device;
  Filter filter;
  Block color,guide;
  unsigned width,height;
} o={.lock=PTHREAD_MUTEX_INITIALIZER};

bool pt_oidn_requested(void) {
  const char *mode=getenv("BLOODSHOT_DENOISE");
  return mode && !strcmp(mode,"oidn");
}

static const char *fault(void) {
  static char text[256];
  const char *detail=NULL;
  if (!o.oidnGetDeviceError(o.device,&detail)) return NULL;
  snprintf(text,sizeof text,"OIDN: %s",detail ? detail : "unknown error");
  return text;
}

static void *open_library(void) {
  const char *path=getenv("BLOODSHOT_OIDN_LIB");
  if (path && *path) return dlopen(path,RTLD_NOW|RTLD_LOCAL);
  const char *home=getenv("HOME");
  char own[1024];
  if (home && (size_t)snprintf(own,sizeof own,"%s/.local/opt/oidn/lib/libOpenImageDenoise.so.2",home)<sizeof own) {
    void *lib=dlopen(own,RTLD_NOW|RTLD_LOCAL);
    if (lib) return lib;
  }
  return dlopen("libOpenImageDenoise.so.2",RTLD_NOW|RTLD_LOCAL);
}

static const char *open_device(void) {
  void *lib=open_library();
  if (!lib) {
    static char text[768];
    const char *why=dlerror();
    snprintf(text,sizeof text,"cannot load Open Image Denoise; set BLOODSHOT_OIDN_LIB to libOpenImageDenoise.so.2 (%s)",why ? why : "not found");
    return text;
  }
#define LOAD(type,name,args) if (!(o.name=(type (*) args)dlsym(lib,#name))) return "Open Image Denoise 2.x is missing " #name;
  OIDN_CALLS(LOAD)
#undef LOAD
  o.device=o.oidnNewDevice(DeviceCuda);
  if (!o.device) return "OIDN has no CUDA device";
  o.oidnCommitDevice(o.device);
  return fault();
}

static const char *resize(unsigned w,unsigned h) {
  if (o.filter && o.width==w && o.height==h) return NULL;
  if (o.filter) o.oidnReleaseFilter(o.filter);
  if (o.color) o.oidnReleaseBuffer(o.color);
  if (o.guide) o.oidnReleaseBuffer(o.guide);
  o.filter=NULL; o.color=NULL; o.guide=NULL;
  size_t n=(size_t)w*h;
  o.color=o.oidnNewBuffer(o.device,n*sizeof(V4));
  o.guide=o.oidnNewBuffer(o.device,n*sizeof(Guide));
  o.filter=o.oidnNewFilter(o.device,"RT");
  if (!o.color || !o.guide || !o.filter) {
    const char *error=fault();
    return error ? error : "OIDN cannot allocate the frame";
  }
  o.oidnSetFilterImage(o.filter,"color",o.color,Float3,w,h,0,sizeof(V4),0);
  o.oidnSetFilterImage(o.filter,"albedo",o.guide,Float3,w,h,offsetof(Guide,tint),sizeof(Guide),0);
  o.oidnSetFilterImage(o.filter,"normal",o.guide,Float3,w,h,offsetof(Guide,normal),sizeof(Guide),0);
  o.oidnSetFilterImage(o.filter,"output",o.color,Float3,w,h,0,sizeof(V4),0);
  o.oidnSetFilterBool(o.filter,"hdr",true);
  const char *quality=getenv("BLOODSHOT_DENOISE_QUALITY");
  o.oidnSetFilterInt(o.filter,"quality",quality && !strcmp(quality,"balanced") ? QualityBalanced : QualityHigh);
  o.oidnCommitFilter(o.filter);
  o.width=w; o.height=h;
  return fault();
}

const char *pt_oidn(Exposure *e) {
  pthread_mutex_lock(&o.lock);
  if (!o.device && !o.failed) o.failed=open_device();
  const char *error=o.failed;
  if (!error) error=resize(e->width,e->height);
  if (!error) {
    size_t n=(size_t)e->width*e->height;
    o.oidnWriteBuffer(o.color,0,n*sizeof(V4),e->output);
    o.oidnWriteBuffer(o.guide,0,n*sizeof(Guide),e->guide);
    o.oidnExecuteFilter(o.filter);
    o.oidnReadBuffer(o.color,0,n*sizeof(V4),e->output);
    error=fault();
  }
  pthread_mutex_unlock(&o.lock);
  return error;
}
