// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Templates/Tuple.h"

#define UE_API COOKER_API

namespace UE::Cook
{

/** Key: source label used in harvest warnings (e.g. "GFP:<PluginName>"). Value: selector JSON text. */
using FSelectorClassHarvestDocument = TPair<FString, FString>;

DECLARE_MULTICAST_DELEGATE_OneParam(FGatherSelectorClassHarvestDocuments, TArray<FSelectorClassHarvestDocument>& /* OutDocuments */);

/** Lets game feature plugins add selector JSON to the classes harvested into Engine.SelectorClassHierarchy. */
struct FGFPSelectorClassHarvest
{
	/** Broadcast by FSelectorFileArtifact once per platform at the end of the cook. */
	static UE_API FGatherSelectorClassHarvestDocuments GatherDocuments;
};

} // namespace UE::Cook

#undef UE_API
