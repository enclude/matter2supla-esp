// SPDX-FileCopyrightText: 2026 Zjawa.IT - Jarosław Zjawiński <kontakt@zjawa.it>
// SPDX-License-Identifier: GPL-2.0-or-later
#include "m2s_mem.h"

#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace m2s {
namespace {

struct Out {
  char* buf;
  size_t cap;
  size_t len;
};

void outf(Out& o, const char* fmt, ...) {
  if (o.cap == 0 || o.len >= o.cap - 1) return;
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(o.buf + o.len, o.cap - o.len, fmt, ap);
  va_end(ap);
  if (n > 0) o.len += (static_cast<size_t>(n) < o.cap - o.len) ? static_cast<size_t>(n) : o.cap - o.len - 1;
}

struct Block {
  uintptr_t ptr;
  uint32_t size;
  bool stack;  // blok zawiera stos któregoś zadania
};

constexpr uint32_t kBucketMax[] = {32, 64, 128, 512, 2048, UINT32_MAX};
constexpr int kBuckets = sizeof(kBucketMax) / sizeof(kBucketMax[0]);
constexpr int kMaxBig = 160;

struct Walk {
  Block* big;
  int nbig;
  uint32_t cnt[kBuckets];
  uint32_t sum[kBuckets];
  uint32_t used;
  uint32_t used_cnt;
  uint32_t free_sum;
  uint32_t free_cnt;
};

// Wywoływane z blokadą sterty: bez alokacji i bez wypisywania.
bool walker(walker_heap_into_t, walker_block_info_t b, void* user) {
  Walk* w = static_cast<Walk*>(user);
  if (!b.used) {
    w->free_sum += b.size;
    w->free_cnt++;
    return true;
  }
  w->used += b.size;
  w->used_cnt++;
  int i = 0;
  while (b.size > kBucketMax[i]) i++;
  w->cnt[i]++;
  w->sum[i] += b.size;
  if (b.size >= 512 && w->nbig < kMaxBig) w->big[w->nbig++] = {reinterpret_cast<uintptr_t>(b.ptr), static_cast<uint32_t>(b.size), false};
  return true;
}

}  // namespace

size_t mem_report(char* buf, size_t cap) {
  Out o{buf, cap, 0};
  if (cap) buf[0] = 0;

  multi_heap_info_t in = {};
  heap_caps_get_info(&in, MALLOC_CAP_INTERNAL);
  multi_heap_info_t ps = {};
  heap_caps_get_info(&ps, MALLOC_CAP_SPIRAM);
  outf(o, "sterta wewnętrzna: razem %u B, wolne %u B, zajęte %u B, minimum wolnego %u B, największy blok %u B, wolnych bloków %u\n",
       (unsigned)heap_caps_get_total_size(MALLOC_CAP_INTERNAL), (unsigned)in.total_free_bytes, (unsigned)in.total_allocated_bytes,
       (unsigned)in.minimum_free_bytes, (unsigned)in.largest_free_block, (unsigned)in.free_blocks);
  outf(o, "PSRAM: razem %u B, wolne %u B, zajęte %u B, minimum wolnego %u B\n", (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
       (unsigned)ps.total_free_bytes, (unsigned)ps.total_allocated_bytes, (unsigned)ps.minimum_free_bytes);
  outf(o, "DMA (wewnętrzna): wolne %u B\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));

  Walk* w = static_cast<Walk*>(heap_caps_calloc(1, sizeof(Walk), MALLOC_CAP_SPIRAM));
  Block* big = static_cast<Block*>(heap_caps_calloc(kMaxBig, sizeof(Block), MALLOC_CAP_SPIRAM));
  UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
  TaskStatus_t* ts = static_cast<TaskStatus_t*>(heap_caps_calloc(n, sizeof(TaskStatus_t), MALLOC_CAP_SPIRAM));
  if (!w || !big || !ts) {
    outf(o, "(brak pamięci na raport)\n");
    free(w);
    free(big);
    free(ts);
    return o.len;
  }
  w->big = big;
  n = uxTaskGetSystemState(ts, n, nullptr);
  heap_caps_walk(MALLOC_CAP_INTERNAL, walker, w);

  // Zadania, od największego stosu; rozmiar stosu = rozmiar bloku sterty, w którym leży (stosy statyczne: "-").
  struct Row {
    const char* name;
    uint32_t size;
    uint32_t hwm;
    bool ext;
    UBaseType_t prio;
  };
  Row* rows = static_cast<Row*>(heap_caps_calloc(n, sizeof(Row), MALLOC_CAP_SPIRAM));
  uint32_t stack_int = 0, stack_ext = 0;
  if (rows) {
    for (UBaseType_t i = 0; i < n; i++) {
      const uintptr_t base = reinterpret_cast<uintptr_t>(ts[i].pxStackBase);
      Row& r = rows[i];
      r.name = ts[i].pcTaskName;
      r.hwm = ts[i].usStackHighWaterMark;
      r.ext = esp_ptr_external_ram(ts[i].pxStackBase);
      r.prio = ts[i].uxCurrentPriority;
      for (int j = 0; j < w->nbig; j++) {
        if (base >= big[j].ptr && base < big[j].ptr + big[j].size) {
          r.size = big[j].size;
          big[j].stack = true;
          break;
        }
      }
      if (!r.ext) stack_int += r.size;
    }
    // stosy w PSRAM nie są w spisie bloków wewnętrznych - rozmiar nieznany, liczymy tylko zapas
    qsort(rows, n, sizeof(Row), [](const void* a, const void* b) {
      const Row* x = static_cast<const Row*>(a);
      const Row* y = static_cast<const Row*>(b);
      return x->size < y->size ? 1 : (x->size > y->size ? -1 : strcmp(x->name, y->name));
    });
    outf(o, "\nzadania (%u): nazwa, stos [B] (z bloku sterty; '-' = statyczny lub w PSRAM), najmniej wolnego [B], położenie, priorytet\n",
         (unsigned)n);
    for (UBaseType_t i = 0; i < n; i++) {
      const Row& r = rows[i];
      char sz[12];
      if (r.size) snprintf(sz, sizeof(sz), "%u", (unsigned)r.size);
      else snprintf(sz, sizeof(sz), "-");
      outf(o, "  %-16s %6s %6u %-6s %2u\n", r.name, sz, (unsigned)r.hwm, r.ext ? "PSRAM" : "wewn.", (unsigned)r.prio);
      if (r.ext) stack_ext++;
    }
    outf(o, "stosy zadań w pamięci wewnętrznej (z bloków sterty): %u B; zadań ze stosem w PSRAM: %u\n", (unsigned)stack_int, (unsigned)stack_ext);
    free(rows);
  }

  outf(o, "\nzajęte bloki sterty wewnętrznej: %u bloków, %u B; wolne: %u bloków, %u B\n", (unsigned)w->used_cnt, (unsigned)w->used,
       (unsigned)w->free_cnt, (unsigned)w->free_sum);
  uint32_t lo = 0;
  for (int i = 0; i < kBuckets; i++) {
    if (kBucketMax[i] == UINT32_MAX) outf(o, "  > %5u B: %4u bloków, %6u B\n", (unsigned)lo, (unsigned)w->cnt[i], (unsigned)w->sum[i]);
    else outf(o, "  %4u-%4u B: %4u bloków, %6u B\n", (unsigned)lo + 1, (unsigned)kBucketMax[i], (unsigned)w->cnt[i], (unsigned)w->sum[i]);
    lo = kBucketMax[i];
  }
  // Duże bloki, które nie są stosami: rozmiary w kolejności malejącej, z liczbą powtórzeń (np. bufory Wi-Fi ok. 1,6 KB).
  qsort(big, w->nbig, sizeof(Block), [](const void* a, const void* b) {
    const Block* x = static_cast<const Block*>(a);
    const Block* y = static_cast<const Block*>(b);
    return x->size < y->size ? 1 : (x->size > y->size ? -1 : 0);
  });
  outf(o, "bloki >= 512 B poza stosami (rozmiar x liczba):");
  uint32_t other = 0;
  for (int j = 0; j < w->nbig;) {
    if (big[j].stack) {
      j++;
      continue;
    }
    int k = j, cnt = 0;
    while (k < w->nbig && big[k].size == big[j].size) {
      if (!big[k].stack) {
        cnt++;
        other += big[k].size;
      }
      k++;
    }
    outf(o, " %u x%d", (unsigned)big[j].size, cnt);
    j = k;
  }
  outf(o, "\nrazem bloki >= 512 B poza stosami: %u B%s\n", (unsigned)other, w->nbig >= kMaxBig ? " (lista ucięta)" : "");

  free(ts);
  free(big);
  free(w);
  return o.len;
}

void mem_dump() {
  constexpr size_t kCap = 12 * 1024;
  char* buf = static_cast<char*>(heap_caps_malloc(kCap, MALLOC_CAP_SPIRAM));
  if (!buf) {
    printf("m2s: brak pamięci na raport\n");
    return;
  }
  mem_report(buf, kCap);
  // wypisywanie w kawałkach: długi tekst naraz potrafi zgubić znaki na konsoli
  for (size_t i = 0, len = strlen(buf); i < len; i += 256) printf("%.*s", (int)(len - i < 256 ? len - i : 256), buf + i);
  free(buf);
}

}  // namespace m2s
