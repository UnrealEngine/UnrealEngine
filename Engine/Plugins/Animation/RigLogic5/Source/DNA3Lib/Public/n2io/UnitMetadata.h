// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Flags.h"
#include "n2io/Macros.h"
#include "n2io/TypeDefs.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstdint>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// The status of ONE unit declaration, never of the whole schema: how the
// schema says that declaration's units are READ, never whether they
// may be written (n2io writes a unit under any declared version): the
// UnitDef's n2io::Readable gives Readable, n2io::NeedsConvert gives
// NeedsConvert, neither gives Unstated (the latest of a type states none).
// Neither a verdict nor a unit's residency (UnitStatus).
enum class SchemaStatus : std::uint8_t {
    Unstated,
    Readable,
    NeedsConvert
};

// One unit type's declaration: its IDENTITY, stored layout (size,
// alignment), declared flags and schema status. Under the schema walk its
// declared tree arrives as the events that follow.
struct UnitMetadata {
    const char* unitLabel;  // the schema unit label; nullptr when unlabeled
    UnitType type;
    VersionType version;
    VersionType fileVersion;  // the file version this unit version enters at
    // The entry bits the declaration states, in the entry's own encoding: of
    // kDeclaredFlagsMask alone where the schema walk forms it; a declaration
    // a caller forms may hold more, so a reader of one masks.
    FlagsType flags;
    // Beside the flags, not last: a positional list written without it puts
    // an integer here, which a scoped enum refuses to compile, where at the
    // end the list would compile with the member defaulted.
    SchemaStatus schemaStatus;
    std::uint32_t size;       // the unit root's stored size
    std::uint32_t alignment;  // the unit root's stored alignment
};

}  // namespace n2io
