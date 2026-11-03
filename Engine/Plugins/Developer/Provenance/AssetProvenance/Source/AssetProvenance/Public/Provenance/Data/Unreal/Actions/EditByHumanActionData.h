// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Generic/SourceTypes/EHumanEditType.h"
#include "Provenance/Data/Unreal/UnrealActionData.h"

namespace UE::AssetProvenance
{
/** Everything an Unreal manifest records about an edit performed without a generative model. */
struct FEditByHumanActionData : FUnrealActionData
{
	/** Whether a person did the work or an algorithm they set going did it. */
	EHumanEditType EditType = EHumanEditType::ManualTools;
};
}
