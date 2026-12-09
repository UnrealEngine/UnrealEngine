// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PVSplitImportedMeshLODSettings.h"

#include "PVCommon.h"
#include "ProceduralVegetationModule.h"
#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVImportedMeshLODData.h"

#include "PCGContext.h"
#include "PCGPin.h"
#include "Helpers/PCGHelpers.h"
#include "Utils/PCGLogErrors.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#define LOCTEXT_NAMESPACE "PVSplitImportedMeshLODSettings"

#if WITH_EDITOR
FLinearColor UPVSplitImportedMeshLODSettings::GetNodeTitleColor() const
{
	return PV::NodeColors::InputOutput;
}

FText UPVSplitImportedMeshLODSettings::GetCategoryOverride() const
{
	return PV::Categories::InputOutput;
}

FText UPVSplitImportedMeshLODSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Split Imported Mesh LODs");
}

FText UPVSplitImportedMeshLODSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Unbundle a multi-LOD Imported Mesh into one Imported Mesh per LOD."
		"\n\n"
		"Exposes 'LOD 0'..'LOD N-1' output pins (N = Num LODs). Each LOD entry is routed to the pin matching "
		"its source LOD index, and each output carries its own copy of the shared skeleton plus that LOD's "
		"geometry. LODs beyond Num LODs are dropped (a warning is logged). Reverses Combine Imported Mesh LODs."
	);
}
#endif

FName UPVSplitImportedMeshLODSettings::GetLODPinLabel(int32 InLODIndex)
{
	return FName(*FString::Printf(TEXT("LOD %d"), InLODIndex));
}

TArray<FPCGPinProperties> UPVSplitImportedMeshLODSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Properties;

	const FPCGDataTypeIdentifier PinType = GetOutputPinTypeIdentifier();
	const int32 NumPins = FMath::Max(NumLODs, 1);
	for (int32 LODIndex = 0; LODIndex < NumPins; ++LODIndex)
	{
		FPCGPinProperties& Pin = Properties.Emplace_GetRef(GetLODPinLabel(LODIndex), PinType);
		Pin.SetAllowMultipleConnections(true);
		Pin.bAllowMultipleData = false;
#if WITH_EDITORONLY_DATA
		Pin.Tooltip = FText::Format(
			LOCTEXT("LODPinTooltip", "Imported Mesh for LOD {0}: that LOD's geometry bound to its own copy of the shared skeleton."),
			FText::AsNumber(LODIndex));
#endif
	}

	return Properties;
}

FPCGDataTypeIdentifier UPVSplitImportedMeshLODSettings::GetInputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoImportedMeshLOD::AsId() };
}

FPCGDataTypeIdentifier UPVSplitImportedMeshLODSettings::GetOutputPinTypeIdentifier() const
{
	return FPCGDataTypeIdentifier{ FPVDataTypeInfoImportedMesh::AsId() };
}

FPCGElementPtr UPVSplitImportedMeshLODSettings::CreateElement() const
{
	return MakeShared<FPVSplitImportedMeshLODElement>();
}

bool FPVSplitImportedMeshLODElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVSplitImportedMeshLODElement::ExecuteInternal);

	check(InContext);

	const UPVSplitImportedMeshLODSettings* Settings = InContext->GetInputSettings<UPVSplitImportedMeshLODSettings>();
	check(Settings);

	const int32 NumOutputs = FMath::Max(Settings->NumLODs, 1);

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	for (const FPCGTaggedData& Input : Inputs)
	{
		const UPVImportedMeshLODData* LODData = Cast<UPVImportedMeshLODData>(Input.Data);
		if (!LODData)
		{
			PCGLog::InputOutput::LogInvalidInputDataError(InContext);
			continue;
		}

		for (const FPVLODMeshEntry& Entry : LODData->GetLODEntries())
		{
			if (Entry.SourceLODIndex < 0 || Entry.SourceLODIndex >= NumOutputs)
			{
				// No pin for this LOD at the current Num LODs setting - drop it, but say so.
				PCGLog::LogWarningOnGraph(
					FText::Format(LOCTEXT("DroppedLOD", "LOD {0} has no output pin (increase Num LODs to keep it)"), FText::AsNumber(Entry.SourceLODIndex)),
					InContext);
				continue;
			}

			// Each output owns its own skeleton copy (no cross-object skeleton sharing); the mesh entry itself
			// is immutable and carried forward by ref-count.
			UPVImportedMeshData* OutImportedMesh = FPCGContext::NewObject_AnyThread<UPVImportedMeshData>(InContext);
			FManagedArrayCollection SkeletonCopy;
			LODData->GetCollection().CopyTo(&SkeletonCopy);
			OutImportedMesh->Initialize(MoveTemp(SkeletonCopy));
			OutImportedMesh->SetSharedMesh(Entry.Mesh, Entry.MeshCrc);

			FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef();
			Output.Data = OutImportedMesh;
			Output.Pin = UPVSplitImportedMeshLODSettings::GetLODPinLabel(Entry.SourceLODIndex);
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
