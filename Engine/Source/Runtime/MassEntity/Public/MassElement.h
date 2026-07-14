// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/StructTypeBitSet.h"
#include "Subsystems/Subsystem.h"
#include "Mass/Element.h"

#define UE_API MASSENTITY_API

// The element-bitset types (FMassElementBitSet, FMassFragmentBitSet, FMassTagBitSet, ...) now live in
// MassCore's "Mass/Element.h", included above. Only the USubsystem-keyed bitset remains here for now.
DECLARE_CLASSTYPEBITSET_EXPORTED(UE_API, FMassExternalSubsystemBitSet, USubsystem);

#undef UE_API
