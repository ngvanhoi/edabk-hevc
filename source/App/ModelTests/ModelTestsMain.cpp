/* The copyright in this software is being made available under the BSD
 * License, included below. This software may be subject to other third party
 * and contributor rights, including patent rights, and no such rights are
 * granted under this license.
 */

#include "TestCommon.h"

#ifndef EDABK_HAS_ASAN
thread_local uint64_t g_testAllocCount  = 0;
thread_local bool     g_testTrackAllocs = false;

#if defined(__GNUC__)
#define EDABK_NOINLINE __attribute__((noinline))
#else
#define EDABK_NOINLINE
#endif

EDABK_NOINLINE void* operator new(std::size_t sz)
{
  if (g_testTrackAllocs)
  {
    ++g_testAllocCount;
  }
  void* p = std::malloc(sz ? sz : 1u);
  if (!p)
  {
    throw std::bad_alloc();
  }
  return p;
}

EDABK_NOINLINE void* operator new[](std::size_t sz)
{
  return ::operator new(sz);
}

EDABK_NOINLINE void operator delete(void* p) noexcept
{
  std::free(p);
}

EDABK_NOINLINE void operator delete[](void* p) noexcept
{
  std::free(p);
}

EDABK_NOINLINE void operator delete(void* p, std::size_t) noexcept
{
  std::free(p);
}

EDABK_NOINLINE void operator delete[](void* p, std::size_t) noexcept
{
  std::free(p);
}
#endif

static_assert(!std::is_copy_constructible_v<Quant>, "Quant must be non-copyable");
static_assert(!std::is_copy_assignable_v<Quant>, "Quant must be non-copy-assignable");
static_assert(!std::is_move_constructible_v<Quant>, "Quant must be non-movable");
static_assert(!std::is_move_assignable_v<Quant>, "Quant must be non-move-assignable");
static_assert(!std::is_copy_constructible_v<QuantRDOQ>, "QuantRDOQ must be non-copyable");
static_assert(!std::is_copy_assignable_v<QuantRDOQ>, "QuantRDOQ must be non-copy-assignable");
static_assert(!std::is_move_constructible_v<QuantRDOQ>, "QuantRDOQ must be non-movable");
static_assert(!std::is_move_assignable_v<QuantRDOQ>, "QuantRDOQ must be non-move-assignable");

int main()
{
  runCoreAndExactTests();
  runFastPipelineTests();
  runOptimizationAndSafetyTests();
  std::cout << "ModelTests: ALL PASSED" << std::endl;
  return 0;
}
