// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/PVOutputSettings.h"
#include "PCGContext.h"
#include "DataTypes/PVMeshData.h"
#include "DataTypes/PVFoliageMeshData.h"
#include "Helpers/PCGHelpers.h"
#include "Misc/PackageName.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"


#define LOCTEXT_NAMESPACE "PVOutputSettings"

#if WITH_EDITOR
FText UPVOutputSettings::GetDefaultNodeTitle() const
{
	return ExportSettings.MeshName.IsNone() 
		? LOCTEXT("NodeTitle", "Output") 
		: FText::FromName(ExportSettings.MeshName);
}

FText UPVOutputSettings::GetNodeTooltipText() const 
{ 
	return LOCTEXT("NodeTooltip", 
		"This node allows the user to save the output of the graph as:\n"
		"- Static Mesh\n"
		"- Static Mesh with Nanite Foliage enabled\n"
		"- Skeletal Mesh\n"
		"- Skeletal Mesh with Nanite Foliage enabled\n\n"

		"If the foliage meshes do not contain skeletal data and Skeletal mesh export is selected, it will build the skeletal data for foliage meshes"
	); 
}
#endif

UPVOutputSettings::UPVOutputSettings()
{
	if (PCGHelpers::IsNewObjectAndNotDefault(this))
	{
		static FString DefaultMeshName = "ProceduralVegetationOutput";
		static FString DefaultAssetPath = "/Game/ProceduralVegetation/";
		static FString DefaultWindSettingsPath = "/ProceduralVegetationEditor/SampleAssets/WindSettings/DefaultTreeWindSettings.DefaultTreeWindSettings";
		ExportSettings.Initialize(DefaultAssetPath, DefaultMeshName, DefaultWindSettingsPath);
	}
}

FPCGDataTypeIdentifier UPVOutputSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier::Construct(FPVDataTypeInfoMesh::AsId(), FPVDataTypeInfoFoliageMesh::AsId());
}

TArray<FPCGPinProperties> UPVOutputSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Any);
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(false);
	Pin.bInvisiblePin = true;

	return Properties;
}

FPCGElementPtr UPVOutputSettings::CreateElement() const
{
	return MakeShared<FPVOutputElement>();
}

bool FPVOutputElement::ExecuteInternal(FPCGContext* InContext) const
{
	const UPVOutputSettings* Settings = InContext->GetInputSettings<UPVOutputSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		if (const UPVData* InputData = Cast<UPVData>(Input.Data))
		{
			const FString OutputPath = Settings->ExportSettings.ContentBrowserFolder.Path;
			const FName MeshName = Settings->ExportSettings.MeshName;

			UClass* MeshClass = Settings->ExportSettings.ExportMeshType == EPVExportMeshType::StaticMesh ? UStaticMesh::StaticClass() : USkeletalMesh::StaticClass();
			if (FString Reason; !PV::Utilities::ValidateMeshPathAndName(MeshName.ToString(), OutputPath, MeshClass, Reason))
			{
				PCGLog::LogErrorOnGraph(FText::FromString(Reason), InContext);
				return true;
			}

			FManagedArrayCollection OutCollection = InputData->GetCollection();

			UPVData* ProceduralVegetationData = FPCGContext::NewObject_AnyThread<UPVData>(InContext);
			ProceduralVegetationData->Initialize(MoveTemp(OutCollection));

			InContext->OutputData.TaggedData.Emplace(ProceduralVegetationData);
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
