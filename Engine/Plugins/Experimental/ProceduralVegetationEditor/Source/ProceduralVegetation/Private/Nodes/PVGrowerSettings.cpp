// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerSettings.h"

#include "ProceduralVegetationModule.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "Data/PCGBasePointData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Implementations/PVSeedGenerator.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Engine/StaticMesh.h"

#define LOCTEXT_NAMESPACE "PVGrowerSettings"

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
#endif

TArray<FPCGPinProperties> UPVGrowerSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, GetInputPinTypeIdentifier());
	Pin.SetAllowMultipleConnections(false);
	Pin.SetOverrideOrUserParamPin();
	Pin.bAllowMultipleData = false;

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

bool FPVGrowerElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVGrowerElement::Execute);

	check(InContext);

	const UPVGrowerSettings* Settings = InContext->GetInputSettings<UPVGrowerSettings>();
	
	if (Settings)
	{
		const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
		if (Inputs.IsValidIndex(0))
		{
			if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Inputs[0].Data))
			{
				const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();

				FManagedArrayCollection OutCollection;
		
				FPVGrower::Grow(SkeletonCollection, Settings->GrowerParams, OutCollection);
			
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
			FPVGrower::Grow(SeedPoint, Settings->GrowerParams, OutCollection);
			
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