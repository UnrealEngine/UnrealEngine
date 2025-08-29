// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantMesher.h"
#include "PCGMegaPlantData.h"
#include "Data/PCGBasePointData.h"
#include "Facades/MegaPlantBranchFacade.h"
#include "Facades/MegaPlantProfileFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/MegaPlantMesher.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
void UPCGMegaPlantMesherSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FMegaPlantMesherSettings, DisplacementTexture))
	{
		if (MesherSettings.DisplacementTexture)
		{
			FMegaPlantMesher::ExtractDisplacementData(MesherSettings.DisplacementTexture, MesherSettings.DisplacementValues);
		}
		else
		{
			MesherSettings.DisplacementValues.Empty();
		}

		Modify();
	}
}

void UPCGMegaPlantMesherSettings::PostLoad()
{
	Super::PostLoad();

	if (MesherSettings.DisplacementTexture)
	{
		FMegaPlantMesher::ExtractDisplacementData(MesherSettings.DisplacementTexture, MesherSettings.DisplacementValues);
	}
	else
	{
		MesherSettings.DisplacementValues.Empty();
	}
}
#endif

FPCGElementPtr UPCGMegaPlantMesherSettings::CreateElement() const
{
	return MakeShared<FPCGMegaPlantMesherElement>();
}

bool FPCGMegaPlantMesherElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantMesherElement::Execute);

	check(InContext);

	const UPCGMegaPlantMesherSettings* Settings = InContext->GetInputSettings<UPCGMegaPlantMesherSettings>();
	check(Settings);

	UPCGMegaPlantMesherSettings* MutableSettings = const_cast<UPCGMegaPlantMesherSettings*>(Settings);
	check(MutableSettings);

	MutableSettings->MesherSettings.PlantProfileOptions.Empty();
	MutableSettings->MesherSettings.PlantProfileOptions.Add(TEXT("None"));

	const TArray<FPCGTaggedData>& MegaPlantInputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (!MegaPlantInputs.IsEmpty())
	{
		if (const UPCGMegaPlantData* InputData = Cast<UPCGMegaPlantData>(MegaPlantInputs[0].Data))
		{
			const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();
			auto& MaterialSettings = MutableSettings->MesherSettings.MaterialSettings;
					
			if (!Settings->MesherSettings.bOverrideMaterial || MaterialSettings.MaterialSetups.Num() == 0)
			{
				const MegaPlants::Facades::FBranchFacade BranchFacade(SkeletonCollection);
				const FString TrunkMaterial = BranchFacade.GetTrunkMaterialPath();
				if (!TrunkMaterial.IsEmpty())
				{
					MaterialSettings.SetMaterial(TrunkMaterial, 0);
				}
				else
				{
					MutableSettings->MesherSettings.bOverrideMaterial = true;
				}
			}

			if (const MegaPlants::Facades::FPlantProfileFacade PlantProfileFacade = MegaPlants::Facades::FPlantProfileFacade(SkeletonCollection);
				PlantProfileFacade.NumProfileEntries() > 0)
			{
				for (int32 i = 0; i < PlantProfileFacade.NumProfileEntries(); i++)
				{
					MutableSettings->MesherSettings.PlantProfileOptions.Add(FString::FromInt(i));
				}

				MutableSettings->MesherSettings.bIsPlantProfileDropdownEnabled = true;
			}
			else
			{
				MutableSettings->MesherSettings.bIsPlantProfileDropdownEnabled = false;
			}

			UPCGMegaPlantData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(InContext);

			FGeometryCollection OutGeometryCollection;
			FMegaPlantMesher::GenerateGeometryCollection(SkeletonCollection, Settings->MesherSettings, OutGeometryCollection);

			OutManagedArrayCollectionData->Initialize(MoveTemp(OutGeometryCollection));

			FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
			CollectionOutput.Data = OutManagedArrayCollectionData;
			CollectionOutput.Pin = PCGPinConstants::DefaultOutputLabel;

			// TODO : Figure out if we want to keep the dynamic mesh inn the megaplant data or as a pin
			// UPCGDynamicMeshData* DynamicMeshData = FPCGContext::NewObject_AnyThread<UPCGDynamicMeshData>(InContext);
			// TObjectPtr<UDynamicMesh> OutMesh = NewObject<UDynamicMesh>();
			// FMegaPlantMesher::GenerateDynamicMesh(SkeletonCollection, OutMesh);
			// DynamicMeshData->Initialize(OutMesh, true);
			//
			// FPCGTaggedData& MeshOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
			// MeshOutput.Data = DynamicMeshData;
			// MeshOutput.Pin = TEXT("Mesh");
		}
		else
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}
	}

	return true;
}
