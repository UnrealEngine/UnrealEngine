/*
 *  Use of this source code is governed by a BSD-style license
 *  that can be found in the LICENSE file in the root of the source
 *  tree.
 */

#ifndef RTC_BASE_MEMORY_THREAD_STACK_SIZE_H_
#define RTC_BASE_MEMORY_THREAD_STACK_SIZE_H_

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#include <dlfcn.h>

namespace webrtc {

// Returns the stack size to request for a thread created from `attr`.
//
// glibc carves a thread's static TLS (and its guard) out of the stack the
// thread is given (glibc bug 11787), so a host process with a large static TLS
// leaves a fixed 1 MiB stack too small and pthread_create fails with EINVAL.
// glibc exposes the stack it needs for `attr` through the private
// __pthread_get_minstack, which is resolved with dlsym since it is not part of
// the public ABI. A request below that minimum gets the minimum added on top,
// the same rule as Core's PThreadRunnableThread.h SetThreadAttr. The result is
// rounded up to `page_size`. Only included on Linux (see the callers); a libc
// without the symbol (musl) gets `stack_size` back unchanged.
inline size_t GetTlsAdjustedStackSize(const pthread_attr_t* attr,
                                      size_t stack_size,
                                      size_t page_size) {
  using GetMinStackFunc = size_t (*)(const pthread_attr_t*);
  static const GetMinStackFunc get_min_stack = reinterpret_cast<GetMinStackFunc>(
      dlsym(RTLD_DEFAULT, "__pthread_get_minstack"));
  if (get_min_stack) {
    const size_t min_stack = get_min_stack(attr);
    if (stack_size < min_stack && stack_size <= SIZE_MAX - min_stack) {
      stack_size += min_stack;
      if (page_size > 1) {
        const size_t remainder = stack_size % page_size;
        if (remainder != 0 && stack_size <= SIZE_MAX - (page_size - remainder)) {
          stack_size += page_size - remainder;
        }
      }
    }
  }
  return stack_size;
}

}  // namespace webrtc

#endif  // RTC_BASE_MEMORY_THREAD_STACK_SIZE_H_
