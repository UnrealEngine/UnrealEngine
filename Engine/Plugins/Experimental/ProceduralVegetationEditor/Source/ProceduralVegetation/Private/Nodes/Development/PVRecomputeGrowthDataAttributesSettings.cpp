// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#include "PVRecomputeGrowthDataAttributesSettings.h"
 
#include "DataTypes/PVGrowthData.h"
#include "Helpers/PVAttributesHelper.h"
#include "PVCommon.h"
 
#define LOCTEXT_NAMESPACE "PVRecomputeGrowthDataAttributesSettings"

#if WITH_EDITOR
FLinearColor UPVRecomputeGrowthDataAttributesSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Development;
}

FText UPVRecomputeGrowthDataAttributesSettings::GetCategoryOverride() const
{
	return PV::Categories::Development;
}


FName UPVRecomputeGrowthDataAttributesSettings::GetDefaultNodeName() const
{ 
	return FName(TEXT("RecomputeGrowthDataAttributes")); 
}

FText UPVRecomputeGrowthDataAttributesSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Recompute Growth Data Attributes"); 
}

FText UPVRecomputeGrowthDataAttributesSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip", "Recomputes all growth data attributes using the plant skeleton");
}
#endif

UPVRecomputeGrowthDataAttributesSettings::UPVRecomputeGrowthDataAttributesSettings()
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		bOnlyExposeInDebugMode = true;
		bExposeToLibrary = false;
	}
#endif
}
 
FPCGElementPtr UPVRecomputeGrowthDataAttributesSettings::CreateElement() const
{
	return MakeShared<FPVRecomputeGrowthDataAttributesElement>();
}

FPCGDataTypeIdentifier UPVRecomputeGrowthDataAttributesSettings::GetInputPinTypeIdentifier() const
{
	return PV::Types::SkeletonFamilyInput();
}
 
FPCGDataTypeIdentifier UPVRecomputeGrowthDataAttributesSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}
 
bool FPVRecomputeGrowthDataAttributesElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVRecomputeGrowthDataAttributesElement::Execute);
 
	check(InContext);
 
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVData* InputData = Cast<UPVData>(Input.Data))
		{
			FManagedArrayCollection OutCollection = InputData->GetCollection();

			PV::AttributesHelper::RecomputeAllGrowthDataAttributes(OutCollection);

			// Clone the concrete input type (Growth / ImportedMesh / ImportedMeshLOD), carrying its mesh payloads forward.
			UPVData* OutData = InputData->CloneWithCollection(InContext, MoveTemp(OutCollection));
			InContext->OutputData.TaggedData.Emplace(OutData);
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}
	
	return true; 
}

#undef LOCTEXT_NAMESPACE
