// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGMesher.h"
#include "PVPCGData.h"
#include "Data/PCGBasePointData.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVProfileFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Implementations/PVMesher.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
void UPVPCGMesherSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVMesherSettings, DisplacementTexture))
	{
		if (MesherSettings.DisplacementTexture)
		{
			FPVMesher::ExtractDisplacementData(MesherSettings.DisplacementTexture, MesherSettings.DisplacementValues);
		}
		else
		{
			MesherSettings.DisplacementValues.Empty();
		}

		Modify();
	}
}

void UPVPCGMesherSettings::PostLoad()
{
	Super::PostLoad();

	if (MesherSettings.DisplacementTexture)
	{
		FPVMesher::ExtractDisplacementData(MesherSettings.DisplacementTexture, MesherSettings.DisplacementValues);
	}
	else
	{
		MesherSettings.DisplacementValues.Empty();
	}
}
#endif

FPCGElementPtr UPVPCGMesherSettings::CreateElement() const
{
	return MakeShared<FPVPCGMesherElement>();
}

bool FPVPCGMesherElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVPCGMesherElement::Execute);

	check(InContext);

	const UPVPCGMesherSettings* Settings = InContext->GetInputSettings<UPVPCGMesherSettings>();
	check(Settings);

	UPVPCGMesherSettings* MutableSettings = const_cast<UPVPCGMesherSettings*>(Settings);
	check(MutableSettings);

	MutableSettings->MesherSettings.PlantProfileOptions.Empty();
	MutableSettings->MesherSettings.PlantProfileOptions.Add(TEXT("None"));

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	if (!Inputs.IsEmpty())
	{
		if (const UPVPCGData* InputData = Cast<UPVPCGData>(Inputs[0].Data))
		{
			const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();
			auto& MaterialSettings = MutableSettings->MesherSettings.MaterialSettings;
					
			if (!Settings->MesherSettings.bOverrideMaterial || MaterialSettings.MaterialSetups.Num() == 0)
			{
				const PV::Facades::FBranchFacade BranchFacade(SkeletonCollection);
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

			if (const PV::Facades::FPlantProfileFacade PlantProfileFacade = PV::Facades::FPlantProfileFacade(SkeletonCollection);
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

			UPVPCGData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVPCGData>(InContext);

			FGeometryCollection OutGeometryCollection;
			FPVMesher::GenerateGeometryCollection(SkeletonCollection, Settings->MesherSettings, OutGeometryCollection);

			OutManagedArrayCollectionData->Initialize(MoveTemp(OutGeometryCollection));

			FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
			CollectionOutput.Data = OutManagedArrayCollectionData;
			CollectionOutput.Pin = PCGPinConstants::DefaultOutputLabel;

			// TODO : Figure out if we want to keep the dynamic mesh inn the ProceduralVegetation data or as a pin
			// UPCGDynamicMeshData* DynamicMeshData = FPCGContext::NewObject_AnyThread<UPCGDynamicMeshData>(InContext);
			// TObjectPtr<UDynamicMesh> OutMesh = NewObject<UDynamicMesh>();
			// FPVMesher::GenerateDynamicMesh(SkeletonCollection, OutMesh);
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
