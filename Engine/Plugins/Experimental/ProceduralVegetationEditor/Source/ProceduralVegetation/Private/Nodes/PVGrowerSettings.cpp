// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVGrowerSettings.h"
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
	for (auto Item : Grower.ColliderSettings)
	{
		ViewportObjects.Add(Item.Mesh.Get(), Item.Transform);
	}

	return ViewportObjects;
}
#endif

TArray<FPCGPinProperties> UPVGrowerSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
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
		FManagedArrayCollection OutCollection;
		
		const FPVGrower& Grower = Settings->Grower;
		FPVSeedPoint SeedPoint;
		Grower.Grow(SeedPoint, OutCollection);
			
		UPVGrowthData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVGrowthData>(InContext);
		OutManagedArrayCollectionData->Initialize(MoveTemp(OutCollection));
		
		InContext->OutputData.TaggedData.Emplace(OutManagedArrayCollectionData);
	}
	else
	{
		PCGLog::InputOutput::LogInvalidInputDataError(InContext);
		return true;
	}
	
	return true;
}

#undef LOCTEXT_NAMESPACE