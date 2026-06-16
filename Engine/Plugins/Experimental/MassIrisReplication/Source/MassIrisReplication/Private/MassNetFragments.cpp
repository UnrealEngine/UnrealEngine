// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetFragments.h"

// This TU exists so UHT-generated reflection bodies for the fragment USTRUCTs
// (FMassNetReplicationFragment, FMassNetReplicatedTag, FMassNetSchemaFragment) are
// inlined into a real object file owned by this module instead of compiled as a
// standalone gen.cpp. No hand-written code needed.
#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetFragments)
