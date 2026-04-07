// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVMeshBuilderSettings.h"
#include "ProceduralVegetationModule.h"
#include "PVCommon.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVGrowthData.h"
#include "DataTypes/PVMeshData.h"
#include "Data/PCGBasePointData.h"
#include "DataTypes/PVTextureSetupData.h"
#include "DataTypes/PVPlantProfileData.h"
#include "Facades/PVBranchFacade.h"
#include "Facades/PVProfileFacade.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PVAnalyticsHelper.h"
#include "Implementations/PVMeshBuilder.h"
#include "Implementations/PVTextureSetup.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#define LOCTEXT_NAMESPACE "PVMeshBuilderSettings"

#if WITH_EDITOR
FText UPVMeshBuilderSettings::GetDefaultNodeTitle() const
{ 
	return LOCTEXT("NodeTitle", "Mesh Builder"); 
}

FText UPVMeshBuilderSettings::GetNodeTooltipText() const 
{ 
	return LOCTEXT("NodeTooltip", 
		"Builds a 3D Mesh for the plant based on the structure incoming from previous nodes.\n\n"
		"Users can specify materials to be used for the mesh. By default it uses the materials specified in the Procedural Vegetation Preset. It has 3 groups of settings : \n"
		"- Material\n"
		"- Mesh\n"
		"- Displacement\n"
		"\n\nPress Ctrl + L to lock/unlock node output"
	); 
}

void UPVMeshBuilderSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, DisplacementTexture))
	{
		DisplacementWarnings.Empty();
		if (MesherSettings.DisplacementTexture)
		{
			FPVMeshBuilder::ExtractDisplacementData(MesherSettings.DisplacementTexture, MesherSettings.DisplacementValues, DisplacementWarnings);
		}
		else
		{
			MesherSettings.DisplacementValues.Empty();
		}

		Modify();
	}
	if (PropertyChangedEvent.Property
		&& PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(FPVMeshBuilderParams, MaterialSettings))
	{
		if (MesherSettings.bOverrideMaterial)
		{
			MesherSettings.MaterialSettings = CustomMaterialSettings;
		}
		else
		{
			MesherSettings.MaterialSettings = DefaultMaterialSettings;
		}
	}
}

void UPVMeshBuilderSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	FProperty* Property = PropertyChangedEvent.Property;
	FProperty* MemberProperty = nullptr;

	if (PropertyChangedEvent.PropertyChain.GetActiveMemberNode())
	{
		MemberProperty = PropertyChangedEvent.PropertyChain.GetActiveMemberNode()->GetValue();
	}

	if (MemberProperty && Property)
	{
		if (MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UPVMeshBuilderSettings, MesherSettings))
		{
			FName Name = Property->GetFName();
			
			if(Name == "Material")
			{
				int Index = PropertyChangedEvent.GetArrayIndex("MaterialSetups");

				if (Index >= 0 && MesherSettings.MaterialSettings.MaterialSetups.Num() > Index)
				{
					FString MatPath = MesherSettings.MaterialSettings.MaterialSetups[Index].Material->GetPathName();

					PV::Analytics::SendMaterialChangeEvent(MatPath);
				}
			}
		}
	}
}

void UPVMeshBuilderSettings::PostLoad()
{
	Super::PostLoad();

	DisplacementWarnings.Empty();
	if (MesherSettings.DisplacementTexture)
	{
		FPVMeshBuilder::ExtractDisplacementData(MesherSettings.DisplacementTexture, MesherSettings.DisplacementValues, DisplacementWarnings);
	}
	else
	{
		MesherSettings.DisplacementValues.Empty();
	}
}
#endif

FPCGDataTypeIdentifier UPVMeshBuilderSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoGrowth::AsId() };
}

FPCGDataTypeIdentifier UPVMeshBuilderSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGElementPtr UPVMeshBuilderSettings::CreateElement() const
{
	return MakeShared<FPVMeshBuilderElement>();
}

TArray<FPCGPinProperties> UPVMeshBuilderSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties = Super::InputPinProperties();

	FPCGPinProperties& PlantProfilePin = Properties.Emplace_GetRef(PV::Pins::MeshBuilderPlantProfileInputLabel, FPCGDataTypeIdentifier{ FPVDataTypeInfoPlantProfile::AsId()});
	PlantProfilePin.SetAllowMultipleConnections(false);
	PlantProfilePin.SetAdvancedPin();

	FPCGPinProperties& PinTextureSetup = Properties.Emplace_GetRef(TEXT("Texture Setup"), FPCGDataTypeIdentifier{ FPVDataTypeInfoTextureSetup::AsId()});
	PinTextureSetup.SetAllowMultipleConnections(false);
	PinTextureSetup.SetOverrideOrUserParamPin();
	PinTextureSetup.bAllowMultipleData = false;
	
	return Properties;
}

bool FPVMeshBuilderElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVMeshBuilderElement::Execute);

	check(InContext);

	const UPVMeshBuilderSettings* Settings = InContext->GetInputSettings<UPVMeshBuilderSettings>();
	check(Settings);

	UPVMeshBuilderSettings* MutableSettings = const_cast<UPVMeshBuilderSettings*>(Settings);
	check(MutableSettings);

	FManagedArrayCollection PlantProfileCollection;

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PV::Pins::MeshBuilderPlantProfileInputLabel))
	{
		if(const UPVPlantProfileData* Profile = Cast<UPVPlantProfileData>(Input.Data))
		{
			PlantProfileCollection = Profile->GetCollection();
		}		
	}

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	const TArray<FPCGTaggedData>& InputTextureSetups = InContext->InputData.GetInputsByPin(TEXT("Texture Setup"));
	if (!Inputs.IsEmpty())
	{
		if (const UPVGrowthData* InputData = Cast<UPVGrowthData>(Inputs[0].Data))
		{
			const FManagedArrayCollection& SkeletonCollection = InputData->GetCollection();
			auto& MaterialSettings = MutableSettings->MesherSettings.MaterialSettings;
					
			if (!Settings->MesherSettings.bOverrideMaterial )
			{
				const PV::Facades::FBranchFacade BranchFacade(SkeletonCollection);
				const FString TrunkMaterial = BranchFacade.GetTrunkMaterialPath();
				const TArray<FVector2f> TrunkURanges = BranchFacade.GetTrunkURange();

				if (InputTextureSetups.IsValidIndex(0) && Cast<UPVTextureSetupData>(InputTextureSetups[0].Data))
				{
					const UPVTextureSetupData* TextureSetup = Cast<UPVTextureSetupData>(InputTextureSetups[0].Data);
					int32 Generation = 0;
					for (const FPVGenerationUVRange& GenerationUVRange : TextureSetup->TextureSetupInfo.GenerationUVs)
					{
						MaterialSettings.SetMaterial(TextureSetup->TextureSetupInfo.Material, FVector2f(GenerationUVRange.OffsetXStart, GenerationUVRange.OffsetXEnd), Generation);
						Generation++;
					}
				}
				else
				{
					int32 Generation = 0;
					for (const FVector2f& URange : TrunkURanges)
					{
						MaterialSettings.SetMaterial(TrunkMaterial, URange, Generation);
						Generation++;
					}
				}

				MutableSettings->DefaultMaterialSettings = MaterialSettings;

				if (!MutableSettings->bCustomMaterialSet)
				{
					MutableSettings->CustomMaterialSettings = MaterialSettings;
					MutableSettings->bCustomMaterialSet = true;
				}
			}
			else
			{
				MutableSettings->CustomMaterialSettings = MaterialSettings;
			}

			if (!Settings->DisplacementWarnings.IsEmpty())
			{
				PCGLog::LogWarningOnGraph(FText::FromString(FString::Format(TEXT("{0} "), {*Settings->DisplacementWarnings})), InContext);
			}

			UPVMeshData* OutManagedArrayCollectionData = FPCGContext::NewObject_AnyThread<UPVMeshData>(InContext);

			PVE_PARAM_DEBUG_INIT(Settings, OutManagedArrayCollectionData);
			
			FGeometryCollection OutGeometryCollection;
			FPVMeshBuilder::GenerateGeometryCollection(SkeletonCollection, PlantProfileCollection, Settings->MesherSettings, OutGeometryCollection);

			PVE_PARAM_DEBUG_END()
			
			FManagedArrayCollection ManagedArrayCollection;
			OutGeometryCollection.CopyTo(&ManagedArrayCollection);
			OutManagedArrayCollectionData->Initialize(MoveTemp(ManagedArrayCollection));

			FPCGTaggedData& CollectionOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
			CollectionOutput.Data = OutManagedArrayCollectionData;
			CollectionOutput.Pin = PCGPinConstants::DefaultOutputLabel;

			// TODO : Figure out if we want to keep the dynamic mesh inn the ProceduralVegetation data or as a pin
			// UPCGDynamicMeshData* DynamicMeshData = FPCGContext::NewObject_AnyThread<UPCGDynamicMeshData>(InContext);
			// TObjectPtr<UDynamicMesh> OutMesh = NewObject<UDynamicMesh>();
			// FPVMeshBuilder::GenerateDynamicMesh(SkeletonCollection, OutMesh);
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

#undef LOCTEXT_NAMESPACE