// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "n2io/Flags.h"
#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstdint>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// One unit type's declaration: its IDENTITY, stored layout (size,
// alignment) and declared flags. Under the schema walk its declared tree
// arrives as the events that follow.
struct UnitMetadata {
    const char* unitLabel;  // the schema unit label; nullptr when unlabeled
    UnitType type;
    VersionType version;
    VersionType fileVersion;  // the file version this unit version enters at
    // The entry bits the declaration states, in the entry's own encoding: of
    // kDeclaredFlagsMask alone where the schema walk forms it; a declaration
    // a caller forms may hold more, so a reader of one masks.
    FlagsType flags;
    std::uint32_t size;       // the unit root's stored size
    std::uint32_t alignment;  // the unit root's stored alignment
};

}  // namespace n2io
