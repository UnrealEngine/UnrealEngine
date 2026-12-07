// Copyright Epic Games, Inc. All Rights Reserved.

#include "trio/Stream.h"

namespace trio {

BoundedIOStream::~BoundedIOStream() = default;

Result BoundedIOStream::flush() {
    return Result{Status::Ok, 0ul};
}

}  // namespace trio
