// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/ContainersFwd.h"

// TSet is an alias of TCompactSet or TSparseSet, declared in ContainersFwd.h.
// Note: CTAD is not supported through the alias, e.g. TSet(TArray<>), because MSVC (up to at least 19.44)
// fails to deduce through alias templates when the aliased type has a user-defined deduction guide.

#if UE_USE_COMPACT_SET_AS_DEFAULT
#include "Containers/CompactSet.h"
#include "Containers/ScriptCompactSet.h"

using FScriptSetLayout = FScriptCompactSetLayout;

template<typename Allocator>
using TScriptSet = TScriptCompactSet<Allocator>;

// Todo: This should be removed when existing code is fixed to explicitly include what it uses
#include "Containers/BitArray.h"

#else

#include "Containers/ScriptSparseSet.h"
#include "Containers/SparseSet.h"

using FScriptSetLayout = FScriptSparseSetLayout;

template<typename Allocator>
using TScriptSet = TScriptSparseSet<Allocator>;

#endif

using FScriptSet = TScriptSet<FDefaultSetAllocator>;
