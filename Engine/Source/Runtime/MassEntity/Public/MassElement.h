// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassSystem.h"
#include "Mass/Element.h"

#define UE_API MASSENTITY_API

// The element-bitset types (FMassElementBitSet, FMassFragmentBitSet, FMassTagBitSet, ...) now live in
// MassCore's "Mass/Element.h", included above. Only the FMassSystem-keyed bitset remains here for now.
DECLARE_STRUCTTYPEBITSET_EXPORTED(UE_API, FMassSystemBitSet, FMassSystem);

using FMassExternalSubsystemBitSet UE_DEPRECATED(5.8, "Use FMassSystemBitSet instead. "
	"Static methods like GetTypeIndex<USubsystem>() no longer work - "
	"use FMassSystemBitSet::GetTypeIndex<FMassSystem_XxxSubsystem>().") = FMassSystemBitSet;

#undef UE_API