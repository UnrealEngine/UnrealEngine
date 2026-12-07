// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna/stream/StreamStatusProvider.h"

namespace dna {

struct DNA;

struct Validator : private StreamStatusProvider {
    static bool validate(const DNA& dna);
};

}  // namespace dna
