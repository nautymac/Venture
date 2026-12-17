// SPDX-License-Identifier: GPL-3.0-or-later
// Apart from the rest of the layer, as surface_turn.cpp is.
#include "quest_layer/game_repairs.h"

#include <android/hardware_buffer.h>
#include <elf.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

namespace venture::quest_layer {
namespace {
const JNIInvokeInterface* original_vm = nullptr;

bool runs_java(JNIEnv* env) {
  if (env->ExceptionCheck()) return true;
  const auto thrown = env->FindClass("java/lang/Throwable");
  const auto create = thrown ? env->GetMethodID(thrown, "<init>", "()V") : nullptr;
  const auto trace = thrown ? env->GetMethodID(thrown, "getStackTrace", "()[Ljava/lang/StackTraceElement;") : nullptr;
  const auto here = create && trace ? env->NewObject(thrown, create) : nullptr;
  const auto frames = here ? static_cast<jobjectArray>(env->CallObjectMethod(here, trace)) : nullptr;
  if (env->ExceptionCheck()) env->ExceptionClear();
  const bool some = frames && env->GetArrayLength(frames) > 0;
  if (frames) env->DeleteLocalRef(frames);
  if (here) env->DeleteLocalRef(here);
  if (thrown) env->DeleteLocalRef(thrown);
  return some;
}
jint detach(JavaVM* vm) {
  JNIEnv* env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK && env && runs_java(env)) return JNI_ERR;
  return original_vm->DetachCurrentThread(vm);
}

// The pictures the library was given last, which it may still be drawing.
std::mutex kept_mutex;
std::array<AHardwareBuffer*, 8> kept{};
std::size_t next_kept = 0;
void acquire(AHardwareBuffer* buffer) {
  AHardwareBuffer_acquire(buffer);
  AHardwareBuffer* oldest = nullptr;
  {
    std::lock_guard lock(kept_mutex);
    oldest = std::exchange(kept[next_kept], buffer);
    next_kept = (next_kept + 1) % kept.size();
  }
  if (oldest) AHardwareBuffer_release(oldest);
}

int repair(dl_phdr_info* info, std::size_t, void* done) {
#if defined(__aarch64__)
  const std::string_view name = info->dlpi_name ? info->dlpi_name : "";
  if (!name.ends_with("/libvulkansurface.so")) return 0;
  const ElfW(Dyn)* dynamic = nullptr;
  for (int i = 0; i < info->dlpi_phnum; ++i)
    if (info->dlpi_phdr[i].p_type == PT_DYNAMIC)
      dynamic = reinterpret_cast<const ElfW(Dyn)*>(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
  const ElfW(Rela)* slots = nullptr;
  const ElfW(Sym)* symbols = nullptr;
  const char* strings = nullptr;
  std::size_t bytes = 0;
  for (; dynamic && dynamic->d_tag != DT_NULL; ++dynamic) {
    const auto at = info->dlpi_addr + dynamic->d_un.d_ptr;
    if (dynamic->d_tag == DT_JMPREL) slots = reinterpret_cast<const ElfW(Rela)*>(at);
    if (dynamic->d_tag == DT_PLTRELSZ) bytes = dynamic->d_un.d_val;
    if (dynamic->d_tag == DT_SYMTAB) symbols = reinterpret_cast<const ElfW(Sym)*>(at);
    if (dynamic->d_tag == DT_STRTAB) strings = reinterpret_cast<const char*>(at);
  }
  if (!slots || !symbols || !strings) return 0;
  void** take = nullptr;
  for (std::size_t i = 0; i < bytes / sizeof(*slots); ++i) {
    const std::string_view wanted = strings + symbols[ELF64_R_SYM(slots[i].r_info)].st_name;
    // A version that gives its pictures back needs no help.
    if (wanted == "AHardwareBuffer_release") return 0;
    if (wanted == "AHardwareBuffer_acquire") take = reinterpret_cast<void**>(info->dlpi_addr + slots[i].r_offset);
  }
  if (!take || *take == reinterpret_cast<void*>(&acquire)) return 0;
  const auto page = std::uintptr_t(sysconf(_SC_PAGESIZE));
  auto* start = reinterpret_cast<void*>(std::uintptr_t(take) & ~(page - 1));
  // The linker left the page read-only; it goes back to that.
  if (mprotect(start, page, PROT_READ | PROT_WRITE) != 0) return 0;
  *take = reinterpret_cast<void*>(&acquire);
  mprotect(start, page, PROT_READ);
  *static_cast<bool*>(done) = true;
#endif
  return 0;
}
int count_loaded(dl_phdr_info* info, std::size_t, void* out) {
  *static_cast<unsigned long long*>(out) = info->dlpi_adds;
  return 1;
}
}  // namespace

void keep_java_threads(JavaVM* vm) {
  static std::once_flag once;
  std::call_once(once, [&] {
    static JNIInvokeInterface table = *vm->functions;
    original_vm = vm->functions;
    table.DetachCurrentThread = &detach;
    vm->functions = &table;
  });
}

bool release_kept_pictures() {
  static std::atomic<unsigned long long> seen{0};
  unsigned long long loaded = 0;
  dl_iterate_phdr(&count_loaded, &loaded);
  if (seen.exchange(loaded, std::memory_order_relaxed) == loaded) return false;
  bool done = false;
  dl_iterate_phdr(&repair, &done);
  return done;
}
}  // namespace venture::quest_layer
