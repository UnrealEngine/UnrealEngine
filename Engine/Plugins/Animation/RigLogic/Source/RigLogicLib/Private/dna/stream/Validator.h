// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna/stream/StreamStatusProvider.h"

namespace dna {

struct DNA;

struct Validator : private StreamStatusProvider {
    static bool validate(const DNA& dna);
};

}  // namespace dna
