// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVCombineImportedMeshLODSettings.h"

#include "PVCommon.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVImportedMeshLODData.h"

#include "Helpers/PVDiffHelpers.h"

#include "PCGContext.h"
#include "PCGPin.h"
#include "Helpers/PCGHelpers.h"
#include "Utils/PCGLogErrors.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#define LOCTEXT_NAMESPACE "PVCombineImportedMeshLODSettings"

#if WITH_EDITOR
FLinearColor UPVCombineImportedMeshLODSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::InputOutput;
}

FText UPVCombineImportedMeshLODSettings::GetCategoryOverride() const
{
	return PV::Categories::InputOutput;
}

FText UPVCombineImportedMeshLODSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Combine Imported Mesh LODs");
}

FText UPVCombineImportedMeshLODSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Bundle several single-LOD Imported Meshes into one multi-LOD Imported Mesh."
		"\n\n"
		"Connect one Imported Mesh per LOD (e.g. the per-LOD outputs of Mesh Import). The first connection "
		"donates the shared skeleton - every imported LOD traces the same LOD-independent skeleton - and each "
		"connection's retained geometry becomes a LOD entry, numbered in connection order. Skeleton edits on "
		"the bundle then deform every LOD consistently. Reverse it with Split Imported Mesh LODs."
	);
}
#endif

TArray<FPCGPinProperties> UPVCombineImportedMeshLODSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	// Each connected datum becomes one LOD entry, in connection order.
	FPCGPinProperties& Pin = Properties.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, GetInputPinTypeIdentifier());
	Pin.SetRequiredPin();
	Pin.SetAllowMultipleConnections(true);
	Pin.bAllowMultipleData = true;

	return Properties;
}

FPCGDataTypeIdentifier UPVCombineImportedMeshLODSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoImportedMesh::AsId() };
}

FPCGDataTypeIdentifier UPVCombineImportedMeshLODSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoImportedMeshLOD::AsId() };
}

FPCGElementPtr UPVCombineImportedMeshLODSettings::CreateElement() const
{
	return MakeShared<FPVCombineImportedMeshLODElement>();
}

bool FPVCombineImportedMeshLODElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVCombineImportedMeshLODElement::ExecuteInternal);

	check(InContext);

	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	UPVImportedMeshLODData* OutLODData = nullptr;
	// The input that donated the shared skeleton; every later input is checked against it.
	const UPVImportedMeshData* SkeletonSource = nullptr;
	int32 NextLODIndex = 0;
	for (const FPCGTaggedData& Input : Inputs)
	{
		const UPVImportedMeshData* ImportedMesh = Cast<UPVImportedMeshData>(Input.Data);
		if (!ImportedMesh)
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			continue;
		}

		if (!OutLODData)
		{
			// First valid input donates the single shared skeleton; give the bundle its OWN copy so nothing
			// downstream mutates the input's collection (no cross-object skeleton sharing).
			OutLODData = FPCGContext::NewObject_AnyThread<UPVImportedMeshLODData>(InContext);
			FManagedArrayCollection SkeletonCopy;
			ImportedMesh->GetCollection().CopyTo(&SkeletonCopy);
			OutLODData->Initialize(MoveTemp(SkeletonCopy));
			SkeletonSource = ImportedMesh;
		}
		else if (!PV::DiffHelpers::HasSameGrowthDataHierarchy(SkeletonSource->GetCollection(), ImportedMesh->GetCollection()))
		{
			// Every LOD's geometry is bound to the first input's skeleton, so a LOD traced from a different source
			// would silently deform against a skeleton it was never bound to. Bail rather than emit that bundle.
			PCGLog::LogErrorOnGraph(
				LOCTEXT("SkeletonMismatch", "Extracted skeleton and attributes do not match for different LODs"),
				InContext);
			return true;
		}

		if (ImportedMesh->HasMesh())
		{
			// Carry the immutable mesh forward by ref-count (no re-hash) and number it in output order - a bare
			// Imported Mesh does not record which source LOD it came from.
			OutLODData->AddSharedLODMesh(ImportedMesh->GetMesh(), ImportedMesh->GetMeshCrc(), NextLODIndex);
			++NextLODIndex;
		}
	}

	if (!OutLODData)
	{
		return true;
	}

	FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
	Output.Data = OutLODData;
	Output.Pin = PCGPinConstants::DefaultOutputLabel;

	return true;
}

#undef LOCTEXT_NAMESPACE
