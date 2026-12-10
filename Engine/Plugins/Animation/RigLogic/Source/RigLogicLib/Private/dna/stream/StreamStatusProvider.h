// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <status/Provider.h>
#include <trio/types/Status.h>

namespace dna {

struct StreamStatusProvider {
    static sc::StatusProvider status;
    // A verdict the stream preserved that names a device failure, which a reader reports as IOError before judging the
    // bytes: nothing read through a failed transfer can be judged. Ok and OutOfBounds after a full archive run describe
    // the data, not the device (a short stream, a position the data pointed outside it) and are judged with the archive
    static bool isIOFailure(trio::Status streamVerdict);
};

}  // namespace dna
