// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerSettings.h"

#include "PCGAssetExporterUtils.h"
#include "ProceduralVegetationModule.h"
#include "PVCommon.h"
#include "GrowerSettings/PVGrowerPhyllotaxySettings.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "DataAssets/ProceduralVegetationGrowerPreset.h"
#include "DataTypes/PVGrowerSettingsData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Implementations/PVSeedGenerator.h"
#include "Implementations/PVLightDetection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Engine/StaticMesh.h"
#include "Helpers/PCGHelpers.h"

#define LOCTEXT_NAMESPACE "PVGrowerSettings"

void UPVGrowerSettings::PostInitProperties()
{
	Super::PostInitProperties();

	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		GrowerParams.FoliageMesh = TSoftObjectPtr<UStaticMesh>(FSoftObjectPath(
			TEXT("/ProceduralVegetationEditor/DefaultAssets/Visualization/SM_SM_LeafScaled.SM_SM_LeafScaled")));
		GrowerParams.FoliageMesh.LoadAsync(FLoadSoftObjectPathAsyncDelegate::CreateLambda([](const FSoftObjectPath& Path, UObject* Object){}));
	}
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

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPVGrowerSettings, GrowerParams)
		&& PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVGrowerParams, FoliageMesh))
	{
		GrowerParams.CachedLeafMeshGeometry.Reset();
		if (UStaticMesh* Mesh = GrowerParams.FoliageMesh.LoadSynchronous())
		{
			FPVLightDetection::BuildLeafMeshGeometry(Mesh, GrowerParams.CachedLeafMeshGeometry);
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
	Pin.SetNormalPin();
	Pin.bAllowMultipleData = false;

	FPCGPinProperties& PhyllotaxyPin = Properties.Emplace_GetRef(PV::Pins::GrowerPhyllotaxyInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerPhyllotaxy::AsId()});
	PhyllotaxyPin.SetAllowMultipleConnections(true);
	PhyllotaxyPin.SetAdvancedPin();

	FPCGPinProperties& GrowthPin = Properties.Emplace_GetRef(PV::Pins::GrowerGrowthInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerTrunkGrowth::AsId()});
	GrowthPin.SetAllowMultipleConnections(false);
	GrowthPin.SetAdvancedPin();

	FPCGPinProperties& PhototropismPin = Properties.Emplace_GetRef(PV::Pins::GrowerPhototropismInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerPhototropism::AsId()});
	PhototropismPin.SetAllowMultipleConnections(true);
	PhototropismPin.SetAdvancedPin();

	FPCGPinProperties& LightSenescencePin = Properties.Emplace_GetRef(PV::Pins::GrowerLightSenescenceInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerLightSenescence::AsId()});
	LightSenescencePin.SetAllowMultipleConnections(false);
	LightSenescencePin.SetAdvancedPin();

	FPCGPinProperties& GravityPin = Properties.Emplace_GetRef(PV::Pins::GrowerGravityInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerGravity::AsId()});
	GravityPin.SetAllowMultipleConnections(false);
	GravityPin.SetAdvancedPin();

	FPCGPinProperties& AgeSenescencePin = Properties.Emplace_GetRef(PV::Pins::GrowerAgeSenescenceInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerAgeSenescence::AsId()});
	AgeSenescencePin.SetAllowMultipleConnections(false);
	AgeSenescencePin.SetAdvancedPin();

	FPCGPinProperties& BifurcationPin = Properties.Emplace_GetRef(PV::Pins::GrowerBifurcationInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerBifurcation::AsId()});
    BifurcationPin.SetAllowMultipleConnections(false);
    BifurcationPin.SetAdvancedPin();

	FPCGPinProperties& DirectionalPin = Properties.Emplace_GetRef(PV::Pins::GrowerDirectionalInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerDirectional::AsId()});
	DirectionalPin.SetAllowMultipleConnections(true);
	DirectionalPin.SetAdvancedPin();

	FPCGPinProperties& FoliageGrowthPin = Properties.Emplace_GetRef(PV::Pins::GrowerFoliageInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerFoliage::AsId()});
	FoliageGrowthPin.SetAllowMultipleConnections(false);
	FoliageGrowthPin.SetAdvancedPin();

	FPCGPinProperties& AuxinPin = Properties.Emplace_GetRef(PV::Pins::GrowerAuxinInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowerAuxin::AsId()});
	AuxinPin.SetAllowMultipleConnections(true);
	AuxinPin.SetAdvancedPin();
	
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
		
		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerPhyllotaxyInputLabel))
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

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerAuxinInputLabel))
		{
			if (const UPVGrowerAuxinData* Data = Cast<UPVGrowerAuxinData>(TaggedData.Data))
			{
				if (Data->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.Auxin = Data->ParamsWithTargets.Params;
				}

				if (Data->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.bBranchAuxinConditionSameAsTrunk = false;
					GrowerParams.BranchAuxin = Data->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerGrowthInputLabel))
		{
			if (const UPVGrowerTrunkGrowthData* Data = Cast<UPVGrowerTrunkGrowthData>(TaggedData.Data))
			{
				GrowerParams.TrunkGrowth = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerLightSenescenceInputLabel))
		{
			if (const UPVGrowerLightSenescenceData* Data = Cast<UPVGrowerLightSenescenceData>(TaggedData.Data))
			{
				GrowerParams.LightSenescence = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerAgeSenescenceInputLabel))
		{
			if (const UPVGrowerAgeSenescenceData* Data = Cast<UPVGrowerAgeSenescenceData>(TaggedData.Data))
			{
				GrowerParams.AgeSenescence = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerDirectionalInputLabel))
		{
			if (const UPVGrowerDirectionalData* Data = Cast<UPVGrowerDirectionalData>(TaggedData.Data))
			{
				if (Data->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.Directional = Data->ParamsWithTargets.Params;
				}

				if (Data->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.bBranchDirectionalSameAsTrunk = false;
					GrowerParams.BranchDirectional = Data->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerGravityInputLabel))
		{
			if (const UPVGrowerGravityData* Data = Cast<UPVGrowerGravityData>(TaggedData.Data))
			{
				GrowerParams.GravityParams = Data->Params;
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerBifurcationInputLabel))
		{
			if (const UPVGrowerBifurcationData* Data = Cast<UPVGrowerBifurcationData>(TaggedData.Data))
			{
				if (Data->ParamsWithTargets.Targets.bTrunk)
				{
					GrowerParams.Bifurcation = Data->ParamsWithTargets.Params;	
				}
				
				if (Data->ParamsWithTargets.Targets.bBranch)
				{
					GrowerParams.BranchBifurcation = Data->ParamsWithTargets.Params;
				}
			}
		}

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerPhototropismInputLabel))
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

		for (const FPCGTaggedData& TaggedData : InContext->InputData.GetInputsByPin(PV::Pins::GrowerFoliageInputLabel))
		{
			if (const UPVGrowerFoliageData* Data = Cast<UPVGrowerFoliageData>(TaggedData.Data))
			{
				GrowerParams.Foliage = Data->Params;
			}
		}

		const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
		if (Inputs.IsValidIndex(0))
		{
			if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Inputs[0].Data))
			{
				const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();

				if (!PV::Utilities::IsValidGrowthData(SkeletonCollection))
				{
					PCGLog::LogWarningOnGraph(LOCTEXT("InvalidSkeletonInput", "Invalid Input"), InContext);
					return true;
				}

				FManagedArrayCollection OutCollection;
		
				FPVGrower::Grow(SkeletonCollection, GrowerParams, OutCollection, Settings->bUseSplitPoints);
			
				UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
				OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
		
				InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
			}
			else
			{
				UE_LOGF(LogProceduralVegetation, Log, "Invalid Input Data for FPVGrowerElement");
			}
		}
		else
		{
			FManagedArrayCollection OutCollection;
		
			FPVSeedPoint SeedPoint;
			FPVGrower::Grow(SeedPoint, GrowerParams, OutCollection, Settings->bUseSplitPoints);
			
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