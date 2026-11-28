// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/NoRefStreamingLODBias.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NoRefStreamingLODBias)

const TCHAR* GNoRefBiasQualityLevelCVarName = TEXT("r.Streaming.NoRefLODBiasQualityLevel");
const TCHAR* GNoRefBiasQualityLevelScalabilitySection = TEXT("ViewDistanceQuality");
static int32 GNoRefBiasQualityLevel = -1;
static FAutoConsoleVariableRef CVarNoRefBiasQualityLevel(
	GNoRefBiasQualityLevelCVarName,
	GNoRefBiasQualityLevel,
	TEXT("The quality level for the no-ref mesh streaming LOD bias"),
	ECVF_Scalability);

FNoRefStreamingLODBias::FNoRefStreamingLODBias()
	: NoRefStreamingLODBias(-1)
{
	NoRefStreamingLODBias.SetQualityLevelCVarForCooking(GNoRefBiasQualityLevelCVarName, GNoRefBiasQualityLevelScalabilitySection);
}

const FPerQualityLevelInt& FNoRefStreamingLODBias::Get() const
{
	return NoRefStreamingLODBias;
}

void FNoRefStreamingLODBias::Set(FPerQualityLevelInt NewValue)
{
	NoRefStreamingLODBias = MoveTemp(NewValue);
}

int32 FNoRefStreamingLODBias::GetCurrent() const
{
	return NoRefStreamingLODBias.GetValue(GNoRefBiasQualityLevel);
}
