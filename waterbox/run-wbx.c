/* run-wbx.c - the host driver that runs core.wbx the way the engine does.
 *
 * Built for the HOST (gcc, links libminiboxhost), so this runs on Linux:
 * natively on CI, inside WSL from a Windows checkout. The flow mirrors the
 * engine: create the sandbox with the layout the package declares, mount a
 * game file if one is given (as the engine mounts it), activate, call Init,
 * deactivate, seal the arena, activate again, then one FrameAdvance per frame
 * with the exports pulled exactly as the engine pulls them. The guest is
 * mapped in-process, so the pointers its exports return can be read directly.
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

/* A savestate is written through a callback that answers 0 for success, like
 * the engine's own sink. */
static int32_t state_write(uintptr_t ud, const uint8_t *data, uintptr_t size) {
  return fwrite(data, 1, (size_t)size, ((freader *)ud)->f) == (size_t)size ? 0 : -1;
}

/* The mounts a game file gets, named as the engine names them: the file under
 * its own name, under "/name" (the alias a direct open gets), and under "rom"
 * (the fixed mount); "rom.name" carries the name the core should open. The
 * names and the readers live for the whole run, because a mount may read its
 * file at any time. */
typedef struct { const uint8_t *data; size_t len, pos; } memreader;

#define MAX_MOUNTS 6
static char mount_names[MAX_MOUNTS][260];
static char rom_name_bytes[260];
static memreader mount_readers[MAX_MOUNTS];
static int mount_count = 0;

static memreader rom_name_reader;

static intptr_t mem_read(uintptr_t ud, uint8_t *data, uintptr_t size) {
  memreader *m = (memreader *)ud;
  size_t n = m->len - m->pos;
  if(n > size) n = size;
  memcpy(data, m->data + m->pos, n);
  m->pos += n;
  return (intptr_t)n;
}

static int mount_file(mb_host *h, const char *name, const char *path, bool writable) {
  if(mount_count >= MAX_MOUNTS) { fprintf(stderr, "run-wbx: too many mounts\n"); return 0; }
  snprintf(mount_names[mount_count], sizeof mount_names[0], "%s", name);
  memreader *m = &mount_readers[mount_count];
  FILE *f = fopen(path, "rb");
  if(!f) { fprintf(stderr, "run-wbx: cannot open %s\n", path); return 0; }
  fseek(f, 0, SEEK_END);
  m->len = (size_t)ftell(f);
  m->pos = 0;
  m->data = malloc(m->len ? m->len : 1);
  fseek(f, 0, SEEK_SET);
  if(m->len && fread((void *)m->data, 1, m->len, f) != m->len) {
    fprintf(stderr, "run-wbx: short read on %s\n", path); fclose(f); return 0;
  }
  fclose(f);
  mb_return r;
  wbx_mount_file(h, mount_names[mount_count], mem_read, (uintptr_t)m, writable, &r);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: mount %s: %s\n", name, r.error_message); return 0; }
  mount_count++;
  return 1;
}

static int mount_game(mb_host *h, const char *path) {
  const char *base = strrchr(path, '/');
  base = base ? base + 1 : path;
  char alias[260];
  snprintf(rom_name_bytes, sizeof rom_name_bytes, "%s", base);
  snprintf(alias, sizeof alias, "/%s", base);
  if(!mount_file(h, base, path, false)) return 0;
  if(strcmp(base, "rom") != 0 && !mount_file(h, "rom", path, false)) return 0;
  if(strcmp(alias, base) != 0 && strcmp(alias, "rom") != 0 && !mount_file(h, alias, path, false)) return 0;
  rom_name_reader.data = rom_name_bytes;
  rom_name_reader.len = strlen(rom_name_bytes);
  rom_name_reader.pos = 0;
  mb_return r;
  wbx_mount_file(h, "rom.name", mem_read, (uintptr_t)&rom_name_reader, false, &r);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: mount rom.name: %s\n", r.error_message); return 0; }
  return 1;
}

static uintptr_t proc(mb_host *h, const char *name) {
  mb_return r;
  wbx_get_proc_addr(h, name, &r);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: no export %s: %s\n", name, r.error_message); exit(2); }
  return r.data;
}
/* An export the engine treats as optional: absent is an answer, not an error. */
static uintptr_t proc_optional(mb_host *h, const char *name) {
  mb_return r;
  wbx_get_proc_addr(h, name, &r);
  if(r.error_message[0]) return 0;
  return r.data;
}
static void die_if_dead(mb_host *h, const char *when) {
  char why[512]; mb_return r;
  wbx_get_death(h, why, sizeof why, &r);
  if(r.data) { fprintf(stderr, "run-wbx: guest dead %s: %s\n", when, why); exit(1); }
}

typedef void (MB_GUEST_ABI *frame_fn)(uint64_t);
typedef const uint32_t *(MB_GUEST_ABI *bgra_fn)(void);
typedef const int16_t *(MB_GUEST_ABI *audio_fn)(void);
typedef int32_t (MB_GUEST_ABI *int_fn)(void);
typedef uint64_t (MB_GUEST_ABI *tstates_fn)(void);

int main(int argc, char **argv) {
  const char *wbx = NULL;
  const char *game = NULL;
  const char *save_state = NULL;
  const char *load_state = NULL;
  uint64_t seed_bhash = 0, seed_mhash = 0;
  bool seeded = false;
  int frames = 300;
  uint64_t input_mask = 0;
  int input_from = -1, input_to = -1;
  const char *settings_file = NULL;
  for(int i = 1; i < argc; i++) {
    if(!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--input-mask") && i + 1 < argc) input_mask = strtoull(argv[++i], NULL, 0);
    else if(!strcmp(argv[i], "--input-from") && i + 1 < argc) input_from = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--input-to") && i + 1 < argc) input_to = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--game") && i + 1 < argc) game = argv[++i];
    else if(!strcmp(argv[i], "--save-state") && i + 1 < argc) save_state = argv[++i];
    else if(!strcmp(argv[i], "--load-state") && i + 1 < argc) load_state = argv[++i];
    else if(!strcmp(argv[i], "--seed-bhash") && i + 1 < argc) { seed_bhash = strtoull(argv[++i], NULL, 16); seeded = true; }
    else if(!strcmp(argv[i], "--seed-mhash") && i + 1 < argc) { seed_mhash = strtoull(argv[++i], NULL, 16); seeded = true; }
    else if(!strcmp(argv[i], "--settings-json") && i + 1 < argc) settings_file = argv[++i];
    else if(!strcmp(argv[i], "--help")) {
      puts("usage: run-wbx [--frames N] [--game FILE] [--settings-json FILE]"
           " [--save-state FILE] [--load-state FILE] [--seed-bhash HEX]"
           " [--seed-mhash HEX] [--input-mask K] [--input-from A] [--input-to B] <core.wbx>");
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

  /* A game file is mounted before the core starts, the way the engine mounts
   * one: under its own name, under "/name", under "rom", with "rom.name"
   * carrying the name. Without one the core boots its built-in ROM. */
  if(game && !mount_game(h, game)) return 1;
  /* The project's settings, mounted the way the engine mounts them: the guest's
   * Init reads them for the board's fit and the picture's border. */
  if(settings_file && !mount_file(h, "settings", settings_file, false)) return 1;

  wbx_activate_host(h, &r);
  /* The engine's Init contract: EXACTLY 1 starts the machine, and anything else
   * is a refusal, with the reason in GetLoadError. Typed int32_t here because
   * that is how the engine calls it: a core returning a C++ bool answers in AL
   * alone, with the rest of the register left over from the last call, and this
   * check is the one that sees it ("nonzero" would not have). */
  {
    const int32_t started = ((int32_t (*)(void))proc(h, "Init"))();
    if(started != 1) {
      die_if_dead(h, "in Init");
      if(started == 0) {
        const char *(*get_load_error)(void) = (const char *(*)(void))proc_optional(h, "GetLoadError");
        const char *reason = get_load_error != NULL ? get_load_error() : NULL;
        fprintf(stderr, "run-wbx: the core refused the file: %s\n",
          reason != NULL && reason[0] ? reason : "(no reason given)");
      } else {
        fprintf(stderr, "run-wbx: Init answered %d, not 1\n", (int)started);
      }
      return 1;
    }
  }
  wbx_deactivate_host(h, &r);
  wbx_seal(h, &r);
  if(r.error_message[0]) { fprintf(stderr, "run-wbx: seal: %s\n", r.error_message); return 1; }
  wbx_activate_host(h, &r);

  /* A savestate is applied after the arena is sealed, which is the point the
   * engine loads one at: the whole machine is bytes in the arena. */
  if(load_state)
  {
    FILE *sf = fopen(load_state, "rb");
    if(!sf) { fprintf(stderr, "run-wbx: cannot open %s\n", load_state); return 1; }
    freader sr = { sf };
    wbx_load_state(h, file_read, (uintptr_t)&sr, &r);
    fclose(sf);
    if(r.error_message[0]) { fprintf(stderr, "run-wbx: load state: %s\n", r.error_message); return 1; }
  }

  frame_fn FrameAdvance = (frame_fn)proc(h, "FrameAdvance");
  bgra_fn GetVideoBgra = (bgra_fn)proc(h, "GetVideoBgra");
  audio_fn GetAudio = (audio_fn)proc(h, "GetAudio");
  int_fn GetAudioSampleCount = (int_fn)proc(h, "GetAudioSampleCount");
  int_fn GetVideoWidth = (int_fn)proc(h, "GetVideoWidth");
  int_fn GetVideoHeight = (int_fn)proc(h, "GetVideoHeight");
  tstates_fn GetTStates = (tstates_fn)proc(h, "GetTStates");
  int_fn InputWasRead = (int_fn)proc(h, "InputWasRead");
  /* The board's fit, as the core applied the settings (harness-only exports). */
  int_fn CovoxPresent = (int_fn)proc_optional(h, "CovoxPresent");
  int_fn TurboSoundPresent = (int_fn)proc_optional(h, "TurboSoundPresent");
  const int covox_fitted = CovoxPresent != NULL ? CovoxPresent() : -1;
  const int turbo_sound_fitted = TurboSoundPresent != NULL ? TurboSoundPresent() : -1;

  const int32_t width = GetVideoWidth();
  const int32_t height = GetVideoHeight();
  if(width <= 0 || height <= 0 || width > 16384 || height > 16384) {
    fprintf(stderr, "run-wbx: the core reports a picture of %dx%d\n", width, height);
    return 1;
  }

  const uint64_t seed = 14695981039346656037ULL;
  uint64_t bhash = seeded ? seed_bhash : seed;
  uint64_t mhash = seeded ? seed_mhash : seed;
  int lag_frames = 0;   /* frames the machine did not poll the player in */
  for(int i = 0; i < frames; i++) {
    const bool held = input_from >= 0 && i >= input_from && (input_to < 0 || i < input_to);
    FrameAdvance(held ? input_mask : 0);
    die_if_dead(h, "in FrameAdvance");
    if(!InputWasRead()) lag_frames++;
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
  if(save_state)
  {
    FILE *sf = fopen(save_state, "wb");
    if(!sf) { fprintf(stderr, "run-wbx: cannot write %s\n", save_state); return 1; }
    freader sw = { sf };
    wbx_save_state(h, state_write, (uintptr_t)&sw, &r);
    fclose(sf);
    if(r.error_message[0]) { fprintf(stderr, "run-wbx: save state: %s\n", r.error_message); return 1; }
  }
  uint64_t state = bhash;
  state = mix_hash(state, mhash);
  state = mix_hash(state, tstates);
  state = mix_hash(state, (uint64_t)frames);
  printf("run-wbx frames=%d tstates=%llu bhash=%016llx mhash=%016llx state=%016llx input=%d lag=%d video=%dx%d covox=%d ts=%d\n",
    frames, (unsigned long long)tstates, (unsigned long long)bhash,
    (unsigned long long)mhash, (unsigned long long)state,
    InputWasRead() ? 1 : 0, lag_frames, width, height,
    covox_fitted, turbo_sound_fitted);
  return 0;
}
