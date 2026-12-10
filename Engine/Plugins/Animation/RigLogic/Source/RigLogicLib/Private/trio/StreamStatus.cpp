// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trio/types/Status.h"

namespace trio {

const char* statusName(Status status) {
    switch (status) {
    case Status::Ok:
        return "Ok";
    case Status::AlreadyOpen:
        return "AlreadyOpen";
    case Status::OpenFailed:
        return "OpenFailed";
    case Status::NotOpen:
        return "NotOpen";
    case Status::NotReadable:
        return "NotReadable";
    case Status::NotWritable:
        return "NotWritable";
    case Status::NullArgument:
        return "NullArgument";
    case Status::OutOfBounds:
        return "OutOfBounds";
    case Status::Overflow:
        return "Overflow";
    case Status::ReadFailed:
        return "ReadFailed";
    case Status::WriteFailed:
        return "WriteFailed";
    case Status::SeekFailed:
        return "SeekFailed";
    case Status::FlushFailed:
        return "FlushFailed";
    case Status::ResizeFailed:
        return "ResizeFailed";
    case Status::CounterpartStalled:
        return "CounterpartStalled";
    }
    return "Unknown";
}

}  // namespace trio
