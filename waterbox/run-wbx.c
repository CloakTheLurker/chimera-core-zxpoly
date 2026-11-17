/* run-wbx.c - the host driver that runs core.wbx the way the engine does.
 *
 * Built for the HOST (gcc, links libminiboxhost), so this runs on Linux:
 * natively on CI, inside WSL from a Windows checkout. The flow mirrors the
 * engine: create the sandbox with the layout the package declares, activate,
 * call Init, deactivate, seal the arena, activate again, then one
 * FrameAdvance per frame with the exports pulled exactly as the engine pulls
 * them. The guest is mapped in-process, so the pointers its exports return
 * can be read directly.
 *
 * Prints the same line as run-native, for the gate to compare:
 *   run-wbx frames=N tstates=T bhash=H mhash=H state=H
 *
 * Sandbox debugging: gdb needs `handle SIGSEGV nostop noprint pass` (miniBox
 * uses SIGSEGV for dirty tracking); a fault prints rip=0x36f0... resolved
 * with `addr2line -f -C -e core.wbx <rip>` (the guest links at 0x36f0...).
 */
#include "minibox.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv1a(const void *data, size_t len, uint64_t h) {
  const unsigned char *p = (const unsigned char *)data;
  while(len--) { h ^= *p++; h *= 1099511628211ULL; }
  return h;
}
static uint64_t mix_hash(uint64_t h, uint64_t v) {
  h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
  return h;
}

typedef struct { FILE *f; } freader;
static intptr_t file_read(uintptr_t ud, uint8_t *data, uintptr_t size) {
  return (intptr_t)fread(data, 1, (size_t)size, ((freader *)ud)->f);
}

static uintptr_t proc(mb_host *h, const char *name) {
  mb_return r;
  wbx_get_proc_addr(h, name, &r);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: no export %s: %s\n", name, r.error_message); exit(2); }
  return r.data;
}
static void die_if_dead(mb_host *h, const char *when) {
  char why[512]; mb_return r;
  wbx_get_death(h, why, sizeof why, &r);
  if(r.data) { fprintf(stderr, "run-wbx: guest dead %s: %s\n", when, why); exit(1); }
}

typedef int (MB_GUEST_ABI *bool_fn)(void);
typedef void (MB_GUEST_ABI *frame_fn)(uint64_t);
typedef const uint32_t *(MB_GUEST_ABI *bgra_fn)(void);
typedef const int16_t *(MB_GUEST_ABI *audio_fn)(void);
typedef int32_t (MB_GUEST_ABI *int_fn)(void);
typedef uint64_t (MB_GUEST_ABI *tstates_fn)(void);

int main(int argc, char **argv) {
  const char *wbx = NULL;
  int frames = 300;
  uint64_t input_mask = 0;
  int input_from = -1, input_to = -1;
  for(int i = 1; i < argc; i++) {
    if(!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--input-mask") && i + 1 < argc) input_mask = strtoull(argv[++i], NULL, 0);
    else if(!strcmp(argv[i], "--input-from") && i + 1 < argc) input_from = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--input-to") && i + 1 < argc) input_to = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--help")) {
      puts("usage: run-wbx [--frames N] [--input-mask K] [--input-from A] [--input-to B] <core.wbx>");
      return 0;
    }
    else wbx = argv[i];
  }
  if(!wbx) { fprintf(stderr, "run-wbx: need <core.wbx>\n"); return 1; }

  FILE *f = fopen(wbx, "rb");
  if(!f) { fprintf(stderr, "run-wbx: cannot open %s\n", wbx); return 1; }

  /* waterbox.config memoryLayoutMiB: {sbrk, sealed, invisible, plain, mmap} */
  mb_memory_layout_template layout = {
    .sbrk_size = 16u<<20, .sealed_size = 16u<<20, .invis_size = 64u<<20,
    .plain_size = 64u<<20, .mmap_size = 512u<<20,
  };
  freader fr = { f };
  mb_return r;
  wbx_create_host(&layout, "core.wbx", file_read, (uintptr_t)&fr, &r);
  fclose(f);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: create: %s\n", r.error_message); return 1; }
  mb_host *h = (mb_host *)r.data;

  /* No firmware and no game: the platform's ROM is built into the core from
   * milestone 2, and the snapshot loader is milestone 6. */
  wbx_activate_host(h, &r);
  if(!((bool_fn)proc(h, "Init"))()) { die_if_dead(h, "in Init"); fprintf(stderr, "run-wbx: Init returned false\n"); return 1; }
  wbx_deactivate_host(h, &r);
  wbx_seal(h, &r);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: seal: %s\n", r.error_message); return 1; }
  wbx_activate_host(h, &r);

  frame_fn FrameAdvance = (frame_fn)proc(h, "FrameAdvance");
  bgra_fn GetVideoBgra = (bgra_fn)proc(h, "GetVideoBgra");
  audio_fn GetAudio = (audio_fn)proc(h, "GetAudio");
  int_fn GetAudioSampleCount = (int_fn)proc(h, "GetAudioSampleCount");
  int_fn GetVideoWidth = (int_fn)proc(h, "GetVideoWidth");
  int_fn GetVideoHeight = (int_fn)proc(h, "GetVideoHeight");
  tstates_fn GetTStates = (tstates_fn)proc(h, "GetTStates");

  const int32_t width = GetVideoWidth();
  const int32_t height = GetVideoHeight();
  if(width <= 0 || height <= 0 || width > 16384 || height > 16384) {
    fprintf(stderr, "run-wbx: the core reports a picture of %dx%d\n", width, height);
    return 1;
  }

  const uint64_t seed = 14695981039346656037ULL;
  uint64_t bhash = seed, mhash = seed;
  for(int i = 0; i < frames; i++) {
    const bool held = input_from >= 0 && i >= input_from && (input_to < 0 || i < input_to);
    FrameAdvance(held ? input_mask : 0);
    die_if_dead(h, "in FrameAdvance");
    const uint32_t *bgra = GetVideoBgra();
    if(!bgra) { fprintf(stderr, "run-wbx: GetVideoBgra returned null\n"); return 1; }
    bhash = fnv1a(bgra, (size_t)width * (size_t)height * 4, bhash);
    int32_t pairs = GetAudioSampleCount();
    if(pairs < 0) pairs = 0;
    if(pairs) {
      const int16_t *audio = GetAudio();
      if(!audio) { fprintf(stderr, "run-wbx: GetAudio returned null\n"); return 1; }
      mhash = fnv1a(audio, (size_t)pairs * 2 * sizeof(int16_t), mhash);
    }
  }

  const uint64_t tstates = GetTStates();
  uint64_t state = bhash;
  state = mix_hash(state, mhash);
  state = mix_hash(state, tstates);
  state = mix_hash(state, (uint64_t)frames);
  printf("run-wbx frames=%d tstates=%llu bhash=%016llx mhash=%016llx state=%016llx\n",
    frames, (unsigned long long)tstates, (unsigned long long)bhash,
    (unsigned long long)mhash, (unsigned long long)state);
  return 0;
}
