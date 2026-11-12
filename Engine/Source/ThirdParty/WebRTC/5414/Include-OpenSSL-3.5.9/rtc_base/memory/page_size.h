// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef RTC_BASE_MEMORY_PAGE_SIZE_H_
#define RTC_BASE_MEMORY_PAGE_SIZE_H_

#include <stddef.h>

namespace webrtc {

// Returns the number of bytes in a memory page. Do not use this to compute
// the number of pages in a block of memory for calling mincore(). On some
// platforms, e.g. iOS, mincore() uses a different page size from what is
// returned by GetSystemPageFileSize().
int GetSystemPageFileSize();

}  // namespace webrtc

#endif  // RTC_BASE_MEMORY_PAGE_SIZE_H_
