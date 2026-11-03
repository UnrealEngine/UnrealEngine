// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Generic/SourceTypes/ECreationSourceType.h"
#include "Provenance/Data/Unreal/UnrealActionData.h"

namespace UE::AssetProvenance
{
/** Everything an Unreal manifest records about an asset created here without a generative model. */
struct FCreationByHumanActionData : FUnrealActionData
{
	/** How the asset came to be. The specification requires this action in particular to state one. */
	ECreationSourceType SourceType = ECreationSourceType::Human;
};
}
