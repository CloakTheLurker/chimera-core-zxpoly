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

/* The debugger exports: the trace, the memory watches and the registers. */
typedef void (MB_GUEST_ABI *trace_enabled_fn)(int32_t);
typedef const char *(MB_GUEST_ABI *cstr_fn)(void);
typedef const uint64_t *(MB_GUEST_ABI *pc_ptr_fn)(void);
typedef void (MB_GUEST_ABI *mem_set_fn)(uint64_t);
typedef int32_t (MB_GUEST_ABI *mem_add_fn)(int32_t, int32_t, uint64_t);
typedef void (MB_GUEST_ABI *mem_remove_fn)(int32_t, int32_t, uint64_t);

typedef struct {
  int kind, scope;
  uint64_t address;
} watch_spec;

typedef struct {
  int kind, scope;
  uint64_t address, value, pc;
  int size;
} watch_hit;

#define MAX_WATCH_SPECS 64
#define MAX_WATCH_HITS 256
static watch_spec g_watches[MAX_WATCH_SPECS];
static int g_watchCount = 0;
static int g_watchMax = 100;
static bool g_watchReplace = false;
static uint64_t g_watchReplacement = 0;
static watch_hit g_hits[MAX_WATCH_HITS];
static int g_hitCount = 0;
static const uint64_t *g_memPc = NULL;

static uintptr_t MB_GUEST_ABI mem_dispatch(uintptr_t kind, uintptr_t scope, uintptr_t address,
    uintptr_t value, uintptr_t size, uintptr_t replacement) {
  if(g_hitCount < g_watchMax && g_hitCount < MAX_WATCH_HITS) {
    watch_hit *h = &g_hits[g_hitCount++];
    h->kind = (int)kind;
    h->scope = (int)scope;
    h->address = address;
    h->value = value;
    h->size = (int)size;
    h->pc = g_memPc != NULL ? *g_memPc : 0;
  }
  if(g_watchReplace && kind == 2 && replacement != 0)
    *(uint64_t *)(uintptr_t)replacement = g_watchReplacement;
  return 0;
}

/* KIND:SCOPE:ADDRESS, the kind by name or number and the address "any". */
static int parse_watch(const char *spec, watch_spec *out) {
  const char *p = spec;
  if(!strncmp(p, "exec", 4)) { out->kind = 0; p += 4; }
  else if(!strncmp(p, "read", 4)) { out->kind = 1; p += 4; }
  else if(!strncmp(p, "write", 5)) { out->kind = 2; p += 5; }
  else {
    char *end = NULL;
    long kind = strtol(p, &end, 0);
    if(end == p) return 0;
    out->kind = (int)kind;
    p = end;
  }
  if(*p++ != ':') return 0;
  char *end = NULL;
  long scope = strtol(p, &end, 10);
  if(end == p) return 0;
  out->scope = (int)scope;
  p = end;
  if(*p++ != ':') return 0;
  if(!strncmp(p, "any", 3) && p[3] == 0) {
    out->address = UINT64_MAX;
    return 1;
  }
  unsigned long long address = strtoull(p, &end, 0);
  if(end == p || *end != 0) return 0;
  out->address = address;
  return 1;
}

/* The trace file, drained exactly as the engine drains it: one frame's lines
 * and a clear, so the next frame starts empty. */
static void dump_trace(FILE *file, const char *buffer, int32_t lines) {
  const char *line = buffer;
  for(int32_t i = 0; i < lines; i++) {
    fprintf(file, "%s\n", line);
    line += strlen(line) + 1;
  }
}

/* Newline-separated export text, one line each, with the label the native
 * harness prints too. */
static void print_lines(const char *label, const char *text) {
  if(text == NULL) return;
  const char *at = text;
  while(*at != 0) {
    const char *end = strchr(at, '\n');
    int n = end != NULL ? (int)(end - at) : (int)strlen(at);
    printf("%s%.*s\n", label, n, at);
    if(end == NULL) break;
    at = end + 1;
  }
}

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
  const char *trace_out = NULL;
  bool trace_hold = false, trace_info = false;
  FILE *trace_file = NULL;
  bool trace_overflowed = false;
  uint64_t memcbAddr = 0;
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
    else if(!strcmp(argv[i], "--trace-out") && i + 1 < argc) trace_out = argv[++i];
    else if(!strcmp(argv[i], "--trace-hold")) trace_hold = true;
    else if(!strcmp(argv[i], "--trace-info")) trace_info = true;
    else if(!strcmp(argv[i], "--watch-max") && i + 1 < argc) g_watchMax = atoi(argv[++i]);
    else if(!strcmp(argv[i], "--watch-replace") && i + 1 < argc) {
      g_watchReplace = true;
      g_watchReplacement = strtoull(argv[++i], NULL, 0);
    }
    else if(!strcmp(argv[i], "--watch") && i + 1 < argc) {
      const char *spec = argv[++i];
      if(g_watchCount >= MAX_WATCH_SPECS) { fprintf(stderr, "run-wbx: too many watches\n"); return 1; }
      if(!parse_watch(spec, &g_watches[g_watchCount])) {
        fprintf(stderr, "run-wbx: --watch wants KIND:SCOPE:ADDRESS, not %s\n", spec);
        return 1;
      }
      g_watchCount++;
    }
    else if(!strcmp(argv[i], "--help")) {
      puts("usage: run-wbx [--frames N] [--game FILE] [--settings-json FILE]"
           " [--save-state FILE] [--load-state FILE] [--seed-bhash HEX]"
           " [--seed-mhash HEX] [--input-mask K] [--input-from A] [--input-to B]"
           " [--trace-out FILE] [--trace-hold] [--trace-info]"
           " [--watch KIND:SCOPE:ADDR] [--watch-max N] [--watch-replace HEX] <core.wbx>");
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
  /* The engine hands the core the guest address of its memory callback before
   * Init; the harness does the same, so the sandbox path is the one tested. */
  if(g_watchCount > 0) {
    mb_return cr;
    wbx_get_callback_addr(h, mem_dispatch, 4, &cr);
    if(cr.error_message[0] || cr.data == 0) {
      fprintf(stderr, "run-wbx: the sandbox would not take the memory callback\n");
      return 1;
    }
    memcbAddr = cr.data;
    mem_set_fn SetMemoryCallback = (mem_set_fn)proc_optional(h, "SetMemoryCallback");
    if(SetMemoryCallback == NULL) {
      fprintf(stderr, "run-wbx: the core has no SetMemoryCallback\n");
      return 1;
    }
    SetMemoryCallback(memcbAddr);
  }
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

  /* The debugger exports, which the engine probes after Init. They are
   * optional to the harness as they are to the engine; the options that need
   * them say so when one is missing. */
  trace_enabled_fn TraceSetEnabled = (trace_enabled_fn)proc_optional(h, "TraceSetEnabled");
  int_fn TraceLines = (int_fn)proc_optional(h, "TraceGetLineCount");
  cstr_fn TraceBuffer = (cstr_fn)proc_optional(h, "TraceGetBuffer");
  void (*TraceClear)(void) = (void (*)(void))proc_optional(h, "TraceClear");
  int_fn TraceOverflow = (int_fn)proc_optional(h, "TraceGetOverflow");
  cstr_fn TraceHeader = (cstr_fn)proc_optional(h, "TraceGetHeader");
  cstr_fn MemScopes = (cstr_fn)proc_optional(h, "GetMemoryCallbackScopes");
  int_fn MemReplaceable = (int_fn)proc_optional(h, "GetMemoryCallbackReplaceable");
  int_fn RegCount = (int_fn)proc_optional(h, "GetRegisterCount");
  cstr_fn RegRoles = (cstr_fn)proc_optional(h, "GetRegisterRoles");
  pc_ptr_fn MemPc = (pc_ptr_fn)proc_optional(h, "GetMemoryCallbackPc");
  mem_add_fn AddWatch = (mem_add_fn)proc_optional(h, "AddMemoryWatch");
  if(MemPc != NULL) g_memPc = MemPc();

  if(trace_info) {
    printf("trace header=%s\n", TraceHeader != NULL ? TraceHeader() : "");
    printf("trace replaceable=%d\n", MemReplaceable != NULL ? MemReplaceable() : 0);
    printf("registers count=%d\n", RegCount != NULL ? RegCount() : 0);
    print_lines("trace scope=", MemScopes != NULL ? MemScopes() : "");
    print_lines("register role=", RegRoles != NULL ? RegRoles() : "");
    return 0;
  }

  if(g_watchCount > 0) {
    if(AddWatch == NULL) {
      fprintf(stderr, "run-wbx: the core has no AddMemoryWatch\n");
      return 1;
    }
    for(int i = 0; i < g_watchCount; i++) {
      if(AddWatch(g_watches[i].kind, g_watches[i].scope, g_watches[i].address) != 1)
        fprintf(stderr, "run-wbx: the watch %d:%d:%llX was refused\n", g_watches[i].kind,
          g_watches[i].scope, (unsigned long long)g_watches[i].address);
    }
  }

  if(trace_out != NULL) {
    if(TraceSetEnabled == NULL || TraceLines == NULL || TraceBuffer == NULL || TraceClear == NULL) {
      fprintf(stderr, "run-wbx: this core has no trace exports\n");
      return 1;
    }
    trace_file = fopen(trace_out, "wb");
    if(trace_file == NULL) {
      fprintf(stderr, "run-wbx: cannot write %s\n", trace_out);
      return 1;
    }
    TraceSetEnabled(1);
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
    if(trace_file != NULL && !trace_hold) {
      const int32_t lines = TraceLines();
      if(lines > 0) dump_trace(trace_file, TraceBuffer(), lines);
      if(TraceOverflow != NULL && TraceOverflow()) trace_overflowed = true;
      TraceClear();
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

  if(g_watchCount > 0) {
    printf("watch hits=%d\n", g_hitCount);
    for(int i = 0; i < g_hitCount; i++) {
      printf("watch hit kind=%d scope=%d addr=%04llX value=%02llX size=%d pc=%04llX\n",
        g_hits[i].kind, g_hits[i].scope, (unsigned long long)g_hits[i].address,
        (unsigned long long)g_hits[i].value, g_hits[i].size,
        (unsigned long long)g_hits[i].pc);
    }
  }
  if(trace_file != NULL) {
    if(trace_hold) {
      const int32_t lines = TraceLines();
      if(lines > 0) dump_trace(trace_file, TraceBuffer(), lines);
    }
    fclose(trace_file);
    const int overflow = trace_overflowed || (TraceOverflow != NULL && TraceOverflow() != 0);
    printf("trace overflow=%d\n", overflow ? 1 : 0);
  }
  return 0;
}
