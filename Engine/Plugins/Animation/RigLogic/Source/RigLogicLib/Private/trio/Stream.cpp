// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trio/Stream.h"

namespace trio {

BoundedIOStream::~BoundedIOStream() = default;

Result BoundedIOStream::flush() {
    return Result{Status::Ok, 0ul};
}

}  // namespace trio
