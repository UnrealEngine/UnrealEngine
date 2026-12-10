// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Resolve a PersistentId to its stored name in the keyed table of a
// fragment that assigned it - for turning Issue.object /
// ChangeRecord.object into user-facing reports.

#include "dna3algo/Defs.h"

#include <n2io/Buffer.h>
#include <n2io/PersistentId.h>

namespace dna3 {

class DNA;
class Fragment;

}  // namespace dna3

namespace dna3algo {

// The object's stored name: the handle of its cell in the DisplayName
// column of the keyed table that assigned `id`, to be re-acquired after a
// structural edit as any n2io::Buffer. An unbound handle (`!name`) means
// no name is read here - objectSlot(fragment, id), whose search this
// lookup is, finds no entry (the handle carries no verdict either), or the
// table stores no name cell at the object's slot; a bound handle of length
// 0 is a stored empty name.
DNA3ALGO_API n2io::Buffer<const char> objectName(const dna3::Fragment& fragment, n2io::PersistentId id);

// The id's embedded (assetId, fragmentId) picks the owning fragment; an
// unbound handle when it is not loaded.
DNA3ALGO_API n2io::Buffer<const char> objectName(const dna3::DNA& dna, n2io::PersistentId id);

}  // namespace dna3algo
