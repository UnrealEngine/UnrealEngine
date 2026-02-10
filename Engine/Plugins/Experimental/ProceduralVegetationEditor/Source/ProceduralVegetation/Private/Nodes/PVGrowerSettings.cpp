// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerSettings.h"

#include "PCGAssetExporterUtils.h"
#include "ProceduralVegetationModule.h"
#include "GrowerSettings/PVGrowerPhyllotaxySettings.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Implementations/PVSeedGenerator.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Engine/StaticMesh.h"

#define LOCTEXT_NAMESPACE "PVGrowerSettings"

namespace GrowerPinsLabels
{
	const FName PhyllotaxyInputLabel = TEXT("Phyllotaxy");
	const FName AxialInputLabel = TEXT("Axial");
	const FName LateralInputLabel = TEXT("Lateral");
	const FName PhototropismInputLabel = TEXT("Phototropism");
	const FName AgeSenescenceInputLabel = TEXT("AgeSenescence");
	const FName GuideInputLabel = TEXT("Guide");
	const FName GravityInputLabel = TEXT("Gravity");
	const FName LeafGrowthInputLabel = TEXT("LeafGrowth");
	const FName TrunkGrowthInputLabel = TEXT("TrunkGrowth");
	const FName BranchingInputLabel = TEXT("Branching");
	const FName RandomAngleInputLabel = TEXT("RandomAngle");
}


#if WITH_EDITOR
FText UPVGrowerSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Grower"); 
}

FText UPVGrowerSettings::GetNodeTooltipText() const
{ 
	return LOCTEXT("NodeTooltip",
		"This node simulates the growth of plant and generate the growth data."
		"\n\nPress Ctrl + L to lock/unlock node output"
	);
}

TMap<UObject*, FTransform> UPVGrowerSettings::GetViewportObjects() const
{
	TMap<UObject*, FTransform> ViewportObjects;
	for (auto Item : GrowerParams.ColliderSettings)
	{
		ViewportObjects.Add(Item.Mesh.Get(), Item.Transform);
	}

	return ViewportObjects;
}

void UPVGrowerSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPVGrowerSettings, Preset))
	{
		if (Preset)
		{
			GrowerParams = Preset->GrowthParams;
		}
	}
	
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

#endif

TArray<FPCGPinProperties> UPVGrowerSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, GetInputPinTypeIdentifier());
	Pin.SetAllowMultipleConnections(false);
	Pin.SetOverrideOrUserParamPin();
	Pin.bAllowMultipleData = false;

	FPCGPinProperties& PhyllotaxyPin = Properties.Emplace_GetRef(GrowerPinsLabels::PhyllotaxyInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerPhyllotaxy::AsId()});
	PhyllotaxyPin.SetAllowMultipleConnections(true);
	PhyllotaxyPin.SetAdvancedPin();

	FPCGPinProperties& AxialPin = Properties.Emplace_GetRef(GrowerPinsLabels::AxialInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerAxial::AsId()});
	AxialPin.SetAllowMultipleConnections(false);
	AxialPin.SetAdvancedPin();

	FPCGPinProperties& PhototropismPin = Properties.Emplace_GetRef(GrowerPinsLabels::PhototropismInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerPhototropism::AsId()});
	PhototropismPin.SetAllowMultipleConnections(true);
	PhototropismPin.SetAdvancedPin();

	FPCGPinProperties& LateralPin = Properties.Emplace_GetRef(GrowerPinsLabels::LateralInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerLateral::AsId()});
	LateralPin.SetAllowMultipleConnections(false);
	LateralPin.SetAdvancedPin();

	FPCGPinProperties& BranchingPin = Properties.Emplace_GetRef(GrowerPinsLabels::BranchingInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerBranching::AsId()});
	BranchingPin.SetAllowMultipleConnections(true);
	BranchingPin.SetAdvancedPin();

	FPCGPinProperties& AgeSenescencePin = Properties.Emplace_GetRef(GrowerPinsLabels::AgeSenescenceInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerAgeSenescence::AsId()});
	AgeSenescencePin.SetAllowMultipleConnections(false);
	AgeSenescencePin.SetAdvancedPin();

	FPCGPinProperties& RandomAnglePin = Properties.Emplace_GetRef(GrowerPinsLabels::RandomAngleInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerRandomAngle::AsId()});
	RandomAnglePin.SetAllowMultipleConnections(true);
	RandomAnglePin.SetAdvancedPin();

	FPCGPinProperties& LeafGrowthPin = Properties.Emplace_GetRef(GrowerPinsLabels::LeafGrowthInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerLeafGrowth::AsId()});
	LeafGrowthPin.SetAllowMultipleConnections(false);
	LeafGrowthPin.SetAdvancedPin();

	FPCGPinProperties& GravityPin = Properties.Emplace_GetRef(GrowerPinsLabels::GravityInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerGravity::AsId()});
	GravityPin.SetAllowMultipleConnections(false);
	GravityPin.SetAdvancedPin();
	
	FPCGPinProperties& TrunkGrowthPin = Properties.Emplace_GetRef(GrowerPinsLabels::TrunkGrowthInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerTrunkGrowth::AsId()});
	TrunkGrowthPin.SetAllowMultipleConnections(false);
	TrunkGrowthPin.SetAdvancedPin();
	
	return Properties;
}

FPCGDataTypeIdentifier UPVGrowerSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}


FPCGDataTypeIdentifier UPVGrowerSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGElementPtr UPVGrowerSettings::CreateElement() const
{
	return MakeShared<FPVGrowerElement>();
}

void UPVGrowerSettings::SaveToPreset() const
{
	FPCGAssetExporterParameters ExportParams;
	ExportParams.bOpenSaveDialog = true;
	
	UPCGAssetExporterUtils::CreateAsset<UProceduralVegetationGrowerPreset>(ExportParams, [this](const FString&, UObject* Asset)
	{
		if (UProceduralVegetationGrowerPreset* GrowerPreset = Cast<UProceduralVegetationGrowerPreset>(Asset))
		{
			GrowerPreset->GrowthParams = GrowerParams;	
		}

		return true;
		
	}, nullptr);
}

void UPVGrowerSettings::ApplyToSelectedPreset() const
{
	if (Preset)
	{
		Preset->GrowthParams = GrowerParams;
	}
}

bool FPVGrowerElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerElement::Execute);

	check(InContext);

	if (const UPVGrowerSettings* Settings = InContext->GetInputSettings<UPVGrowerSettings>())
	{
		FPVGrowerParams GrowerParams = Settings->GrowerParams;
		
		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::PhyllotaxyInputLabel))
		{
			if (const UPVGrowerPhyllotaxyData* PhyllotaxyData = Cast<UPVGrowerPhyllotaxyData>(TaggedData.Data))
			{
				if (PhyllotaxyData->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.Phyllotaxy = PhyllotaxyData->ParamsWithTargets.Params;
				}

				if (PhyllotaxyData->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.bBranchPhyllotaxySameAsTrunk = false;
					GrowerParams.BranchPhyllotaxy = PhyllotaxyData->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::BranchingInputLabel))
		{
			if (const UPVGrowerBranchingData* Data = Cast<UPVGrowerBranchingData>(TaggedData.Data))
			{
				if (Data->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.Branching = Data->ParamsWithTargets.Params;
				}

				if (Data->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.bBranchBranchingConditionSameAsTrunk = false;
					GrowerParams.BranchBranching = Data->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::LateralInputLabel))
		{
			if (const UPVGrowerLateralData* Data = Cast<UPVGrowerLateralData>(TaggedData.Data))
			{
				GrowerParams.LateralParams = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::TrunkGrowthInputLabel))
		{
			if (const UPVGrowerTrunkGrowthData* Data = Cast<UPVGrowerTrunkGrowthData>(TaggedData.Data))
			{
				GrowerParams.TrunkGrowth = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::AgeSenescenceInputLabel))
		{
			if (const UPVGrowerAgeSenescenceData* Data = Cast<UPVGrowerAgeSenescenceData>(TaggedData.Data))
			{
				GrowerParams.AgeSenescence = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::RandomAngleInputLabel))
		{
			if (const UPVGrowerRandomAngleData* Data = Cast<UPVGrowerRandomAngleData>(TaggedData.Data))
			{
				if (Data->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.RandomAngle = Data->ParamsWithTargets.Params;
				}

				if (Data->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.bBranchRandomAngleSameAsTrunk = false;
					GrowerParams.BranchRandomAngle = Data->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::GravityInputLabel))
		{
			if (const UPVGrowerGravityData* Data = Cast<UPVGrowerGravityData>(TaggedData.Data))
			{
				GrowerParams.GravityParams = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::AxialInputLabel))
		{
			if (const UPVGrowerAxialData* Data = Cast<UPVGrowerAxialData>(TaggedData.Data))
			{
				GrowerParams.AxialParams = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::PhototropismInputLabel))
		{
			if (const UPVGrowerPhototropismData* Data = Cast<UPVGrowerPhototropismData>(TaggedData.Data))
			{
				if (Data->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.Phototropism = Data->ParamsWithTargets.Params;	
				}
				
				if (Data->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.bBranchPhototropismSameAsTrunk = false;
					GrowerParams.BranchPhototropism = Data->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(GrowerPinsLabels::LeafGrowthInputLabel))
		{
			if (const UPVGrowerLeafGrowthData* Data = Cast<UPVGrowerLeafGrowthData>(TaggedData.Data))
			{
				GrowerParams.LeafGrowth = Data->Params;
			}
		}

		const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
		if (Inputs.IsValidIndex(0))
		{
			if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Inputs[0].Data))
			{
				const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();

				FManagedArrayCollection OutCollection;
		
				FPVGrower::Grow(SkeletonCollection, GrowerParams, OutCollection);
			
				UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
				OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
		
				InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
			}
			else
			{
				UE_LOG(LogProceduralVegetation, Log, TEXT("Invalid Input Data for FPVGrowerElement"));
			}
		}
		else
		{
			FManagedArrayCollection OutCollection;
		
			FPVSeedPoint SeedPoint;
			FPVGrower::Grow(SeedPoint, GrowerParams, OutCollection);
			
			UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
			OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
		
			InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
		}
	}
	else
	{
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}
	
	return true;
}

#undef LOCTEXT_NAMESPACE