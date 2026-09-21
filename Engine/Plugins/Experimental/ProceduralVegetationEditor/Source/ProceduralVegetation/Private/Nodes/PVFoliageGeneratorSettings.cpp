// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVFoliageGeneratorSettings.h"

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PVCommon.h"
#include "DataTypes/PVFoliagePaletteMeshData.h"
#include "DataTypes/PVMeshData.h"
#include "Facades/PVPlantFacade.h"
#include "UObject/SoftObjectPath.h"
#include "Utils/PCGLogErrors.h"

#if WITH_EDITOR
#include "Implementations/PVFoliageGenerator.h"
#include "PCGGraphExecutionStateInterface.h"
#endif

#define LOCTEXT_NAMESPACE "PVFoliageGeneratorSettings"

#if WITH_EDITOR
static FString GetExecutionSourcePath(const FPCGContext* InContext)
{
	IPCGGraphExecutionSource* ExecutionSource = InContext->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return FString();
	}

	IPCGGraphExecutionSource* OriginalSource = ExecutionSource->GetExecutionState().GetOriginalSource();
	const UObject* SourceObject = Cast<UObject>(OriginalSource ? OriginalSource : ExecutionSource);

	return SourceObject ? SourceObject->GetPathName() : FString();
}

FLinearColor UPVFoliageGeneratorSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::Foliage;
}

FText UPVFoliageGeneratorSettings::GetCategoryOverride() const
{
	return PV::Categories::Foliage;
}

FText UPVFoliageGeneratorSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Foliage Generator - Dev");
}

FText UPVFoliageGeneratorSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Turn a grown plant into a mesh that another plant can use as foliage."
		"\n\n"
		"Takes a meshed plant from a Mesh Builder or Foliage Distributor and produces a single mesh holding that plant's branches together with the foliage placed on them. Connect it to an entry on a Foliage Palette to grow that entry's mesh instead of picking an authored asset."
	);
}
#endif

FPCGDataTypeIdentifier UPVFoliageGeneratorSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoMesh::AsId() };
}

FPCGDataTypeIdentifier UPVFoliageGeneratorSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoFoliagePaletteMesh::AsId() };
}

FPCGElementPtr UPVFoliageGeneratorSettings::CreateElement() const
{
	return MakeShared<FPVFoliageGeneratorElement>();
}

bool FPVFoliageGeneratorElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVFoliageGeneratorElement::Execute);

	check(InContext);

	const UPVFoliageGeneratorSettings* Settings = InContext->GetInputSettings<UPVFoliageGeneratorSettings>();
	check(Settings);

	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
	{
		const UPVMeshData* MeshData = Cast<UPVMeshData>(Input.Data);
		if (!MeshData)
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}

		// A collection carrying no plant numbers is one plant as far as the merge is concerned.
		const PV::Facades::FPlantFacade PlantFacade(MeshData->GetCollection());
		const int32 NumPlants = PlantFacade.IsValid() ? PlantFacade.GetPlantNumbers().Num() : 1;

		if (NumPlants > 1)
		{
			PCGLog::LogWarningOnGraph(
				FText::Format(
					LOCTEXT("MultiPlantInput", "The input carries {0} plants. This node produces one mesh, so all of them are merged into it."),
					FText::AsNumber(NumPlants)
				),
				InContext);
		}

		// Every generation writes to one mesh path, so this hash is all that tells them apart downstream:
		// a constant here leaves the Foliage Palette serving cached results for replaced geometry.
		uint32 ParamsHash = 0;

		if (InContext->DependenciesCrc.IsValid())
		{
			ParamsHash = InContext->DependenciesCrc.GetValue();
		}
		else
		{
			// The executor only fills DependenciesCrc in when the graph cache is on.
			FPCGCrc LocalCrc;
			GetDependenciesCrc(FPCGGetDependenciesCrcParams(&InContext->InputData, Settings, InContext->ExecutionSource.Get()), LocalCrc);

			ParamsHash = LocalCrc.IsValid() ? LocalCrc.GetValue() : 0;
		}

		FSoftObjectPath MeshPath;

#if WITH_EDITOR
		// Overrides execute against a duplicated settings object, whose path would name a fresh package every run.
		const UPVFoliageGeneratorSettings* OriginalSettings = InContext->GetOriginalSettings<UPVFoliageGeneratorSettings>();
		check(OriginalSettings);

		const FString PackageName = FPVFoliageGenerator::MakeMeshPackageName(OriginalSettings->GetPathName(),
			GetExecutionSourcePath(InContext));
		MeshPath = FPVFoliageGenerator::GenerateMesh(MeshData->GetCollection(), MeshData->GetLODs(), PackageName);
#endif

		UPVFoliagePaletteMeshData* OutMeshData = FPCGContext::NewObject_AnyThread<UPVFoliagePaletteMeshData>(InContext);

		// An empty path leaves the Foliage Palette reporting the entry as unfed.
		OutMeshData->Initialize(MeshPath, Settings->MeshBakeState, ParamsHash);

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutMeshData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
