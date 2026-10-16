// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Templates/Tuple.h"

namespace UE::Cook
{

/** Key: source label used in harvest warnings (e.g. "GFP:<PluginName>"). Value: selector JSON text. */
using FSelectorClassHarvestDocument = TPair<FString, FString>;

DECLARE_MULTICAST_DELEGATE_OneParam(FGatherSelectorClassHarvestDocuments, TArray<FSelectorClassHarvestDocument>& /* OutDocuments */);

/** Lets game feature plugins add selector JSON to the classes harvested into Engine.SelectorClassHierarchy. */
struct FGFPSelectorClassHarvest
{
	/** Broadcast by FSelectorFileArtifact once per platform at the end of the cook. */
	static UNREALED_API FGatherSelectorClassHarvestDocuments GatherDocuments;
};

} // namespace UE::Cook
