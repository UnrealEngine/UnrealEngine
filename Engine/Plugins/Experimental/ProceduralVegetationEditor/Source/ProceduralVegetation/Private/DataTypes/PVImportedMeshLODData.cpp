// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVImportedMeshLODData.h"

#include "DataTypes/PVMeshData.h"
#include "Nodes/PVConvertImportedMeshToMeshDataSettings.h"
#include "Nodes/PVSplitImportedMeshLODSettings.h"

#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Helpers/PCGSubgraphHelpers.h"
#include "Serialization/ArchiveCrc32.h"

#define LOCTEXT_NAMESPACE "PVImportedMeshLODData"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoImportedMeshLOD, UPVImportedMeshLODData);

bool FPVDataTypeInfoImportedMeshLOD::SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const
{
	if (OutputType.IsSameType(FPVDataTypeInfoMesh::AsId()))
	{
		// Split exposes every LOD but only LOD 0 is wired onward, so say so up front on the wire tooltip.
		if (OptionalOutCompatibilityMessage)
		{
			*OptionalOutCompatibilityMessage = LOCTEXT("ConversionSplitAndConvert", "Split LODs and convert LOD 0 to Mesh Data");
		}

		// No OptionalOutConversionSettings on purpose - AddConversionNodesTo builds the chain instead.
		return true;
	}

	return FPCGDataTypeInfo::SupportsConversionTo(ThisType, OutputType, OptionalOutConversionSettings, OptionalOutCompatibilityMessage);
}

TOptional<TArray<UPCGNode*>> FPVDataTypeInfoImportedMeshLOD::AddConversionNodesTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin) const
{
	if (!OutputType.IsSameType(FPVDataTypeInfoMesh::AsId()))
	{
		return FPCGDataTypeInfo::AddConversionNodesTo(ThisType, OutputType, InGraph, InUpstreamPin, InDownstreamPin);
	}

	// SpawnNodeAndConnect only wires a node's FIRST in and out pins, so the chain takes two calls plus a cleanup.
	UPCGNode* SplitNode = FPCGSubgraphHelpers::SpawnNodeAndConnect(InGraph, InUpstreamPin, InDownstreamPin, UPVSplitImportedMeshLODSettings::StaticClass());
	if (!SplitNode)
	{
		return {};
	}

	if (SplitNode->GetOutputPins().IsEmpty())
	{
		// SpawnNodeAndConnect already wired the incoming edge, so unwind rather than leave a dead end behind.
		InGraph->RemoveNode(SplitNode);
		return {};
	}

	// Split's first output pin is "LOD 0" (see UPVSplitImportedMeshLODSettings::OutputPinProperties).
	UPCGPin* SplitLODPin = SplitNode->GetOutputPins()[0];
	UPCGNode* ConvertNode = FPCGSubgraphHelpers::SpawnNodeAndConnect(InGraph, SplitLODPin, InDownstreamPin, UPVConvertImportedMeshToMeshDataSettings::StaticClass());
	if (!ConvertNode)
	{
		// Split alone leaves an ImportedMesh feeding a Mesh pin, so drop it rather than leave a bad graph behind.
		InGraph->RemoveNode(SplitNode);
		return {};
	}

	// Drop the placeholder Split -> downstream edge now Convert sits between them; a no-op on single-connection pins.
	InGraph->RemoveEdge(SplitNode, SplitLODPin->Properties.Label, InDownstreamPin->Node, InDownstreamPin->Properties.Label);

	return TArray<UPCGNode*>{ SplitNode, ConvertNode };
}

void UPVImportedMeshLODData::AddLODMesh(FManagedArrayCollection&& InMesh, int32 InSourceLODIndex)
{
	// Hash once, here, while we still hold a mutable collection (the shared mesh is const from here on).
	FArchiveCrc32 CrcArchive;
	CrcArchive << InMesh;

	FPVLODMeshEntry& Entry = LODMeshes.Emplace_GetRef();
	Entry.MeshCrc = CrcArchive.GetCrc();
	Entry.Mesh = MakeShared<const FManagedArrayCollection>(MoveTemp(InMesh));
	Entry.SourceLODIndex = InSourceLODIndex;
}

void UPVImportedMeshLODData::AddSharedLODMesh(TSharedPtr<const FManagedArrayCollection> InMesh, uint32 InCrc, int32 InSourceLODIndex)
{
	FPVLODMeshEntry& Entry = LODMeshes.Emplace_GetRef();
	Entry.Mesh = MoveTemp(InMesh);
	Entry.MeshCrc = InCrc;
	Entry.SourceLODIndex = InSourceLODIndex;
}

void UPVImportedMeshLODData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (bFullDataCrc)
	{
		FString ClassName = StaticClass()->GetPathName();
		Ar << ClassName;

		// The mesh entries live outside the primary (skeleton) collection, so fold their identity in explicitly.
		int32 NumEntries = LODMeshes.Num();
		Ar << NumEntries;
		for (const FPVLODMeshEntry& Entry : LODMeshes)
		{
			uint32 LocalMeshCrc = Entry.MeshCrc;
			int32 LocalLODIndex = Entry.SourceLODIndex;
			Ar << LocalMeshCrc;
			Ar << LocalLODIndex;
		}
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

UPVData* UPVImportedMeshLODData::CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const
{
	// Super builds the correct concrete type and copies the base payload; we add only the LOD entries.
	UPVData* NewData = Super::CloneWithCollection(Context, MoveTemp(InCollection));
	UPVImportedMeshLODData* NewLODData = CastChecked<UPVImportedMeshLODData>(NewData);

	// Carry all immutable per-LOD mesh entries forward unchanged (ref-count bump, no deep copy).
	NewLODData->LODMeshes = LODMeshes;

	return NewData;
}

#undef LOCTEXT_NAMESPACE
