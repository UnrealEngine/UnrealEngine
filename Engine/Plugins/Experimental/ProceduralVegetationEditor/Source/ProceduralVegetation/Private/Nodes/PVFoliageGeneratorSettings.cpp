// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVFoliageGeneratorSettings.h"

#include "PCGCommon.h"
#include "PCGContext.h"
#include "PVCommon.h"
#include "DataTypes/PVFoliagePaletteMeshData.h"
#include "DataTypes/PVMeshData.h"
#include "UObject/SoftObjectPath.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PVFoliageGeneratorSettings"

#if WITH_EDITOR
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
	return LOCTEXT("NodeTitle", "Foliage Generator");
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
		if (!Cast<UPVMeshData>(Input.Data))
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			return true;
		}

		/**
		 * Two generations of this node write to one mesh path, so the hash is the only field that tells them
		 * apart: it is what UPVFoliagePaletteMeshData::AddToCrc feeds downstream, and a constant here would
		 * leave the Foliage Palette and everything below it serving cached results for replaced geometry.
		 */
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

		UPVFoliagePaletteMeshData* OutMeshData = FPCGContext::NewObject_AnyThread<UPVFoliagePaletteMeshData>(InContext);

		// No mesh is built yet, so the palette rejects this path and reports the entry as unfed.
		OutMeshData->Initialize(FSoftObjectPath(), EPVFoliagePaletteMeshBakeState::Transient, ParamsHash);

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = OutMeshData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
