// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreChunkAssignment.h"

#include "Containers/Map.h"
#include "IO/IoBuffer.h"
#include "IO/IoHash.h"
#include "Logging/LogMacros.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/CompactBinary.h"
#include "UObject/NameTypes.h"
#include "ZenStoreHttpClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogIoStoreChunkAssignment, Log, All);

namespace UE::IoStore::Private
{

namespace
{

static bool TryGetChunkAssignmentAttachmentHash(FCbObjectView Op, FIoHash& OutHash)
{
	FCbFieldView ValueField = Op["value"];
	if (ValueField.IsBinaryAttachment() || ValueField.IsHash())
	{
		OutHash = ValueField.AsHash();
		return true;
	}
	return false;
}

static bool TryFindChunkAssignmentAttachmentHash(const FCbObject& OplogObject, FIoHash& OutHash)
{
	for (FCbFieldView EntryField : OplogObject["entries"].AsArrayView())
	{
		FCbObjectView EntryObj = EntryField.AsObjectView();
		if (EntryObj["key"].AsString() != UE::IoStore::Private::ChunkAssignmentOplogKey)
		{
			continue;
		}
		if (TryGetChunkAssignmentAttachmentHash(EntryObj, OutHash))
		{
			return true;
		}
	}
	return false;
}

static TIoStatusOr<FChunkAssignment> ReadChunkAssignment(FZenStoreHttpClient& ZenClient, const FIoHash& AttachmentHash)
{
	// ReadChunk transparently downloads + decompresses; the returned FIoBuffer contains the raw CbObject bytes.
	TIoStatusOr<FIoBuffer> ChunkResult = ZenClient.ReadChunk(AttachmentHash);
	if (!ChunkResult.IsOk())
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read ChunkAssignment attachment ") << LexToString(AttachmentHash)
			<< TEXT(": ") << ChunkResult.Status().ToString();
	}

	FIoBuffer PayloadBuffer = ChunkResult.ConsumeValueOrDie();
	FCbObject Payload(FSharedBuffer::MakeView(PayloadBuffer.GetData(), PayloadBuffer.GetSize()));

	FChunkAssignment Out;
	FChunkAssignment::FromCbObject(Payload, Out);

	return Out;
}

// Set a 12-byte FIoChunkId directly from a compact-binary "id" field (an FCbObjectId).
static void SetChunkIdFromField(FCbFieldView Field, FIoChunkId& OutChunkId)
{
	if (!Field.HasValue())
	{
		return;
	}
	OutChunkId.Set(Field.AsObjectId().GetView());
}

static void ParseBulkDataLookupTable(FCbFieldView Field, TArray<FZenBulkDataLookupTableEntry>& Out)
{
	if (!Field.HasValue())
	{
		return;
	}
	FCbArrayView Array = Field.AsArrayView();
	Out.Reserve(Array.Num());
	for (FCbFieldView EntryField : Array)
	{
		FCbObjectView				EntryObj	= EntryField.AsObjectView();
		FZenBulkDataLookupTableEntry&	Entry		= Out.AddDefaulted_GetRef();
		Entry.SerialOffset			= EntryObj["offset"].AsInt64();
		Entry.DuplicateSerialOffset	= EntryObj["duplicate_offset"].AsInt64();
		Entry.SerialSize			= EntryObj["size"].AsInt64();
		Entry.Flags					= EntryObj["flags"].AsUInt32();
		Entry.CookedIndex			= FBulkDataCookedIndex(static_cast<FBulkDataCookedIndex::ValueType>(EntryObj["cooked_index"].AsUInt32()));
	}
}

static void ParseBulkDataSegments(
	FCbFieldView Field,
	TArray<FBulkDataSegment>& Out)
{
	if (!Field.HasValue())
	{
		return;
	}
	FCbArrayView Array = Field.AsArrayView();
	Out.Reserve(Array.Num());
	for (FCbFieldView SegField : Array)
	{
		FCbObjectView		SegObj		= SegField.AsObjectView();
		FBulkDataSegment&	Segment		= Out.AddDefaulted_GetRef();
		SetChunkIdFromField(SegObj["id"], Segment.ChunkId);
		Segment.Offset	= SegObj["offset"].AsUInt64();
		Segment.Size	= SegObj["size"].AsUInt64();
	}
}

static FIoStatus MissingOplogIdsStatus(const FString& ProjectId, const FString& OplogId)
{
	return FIoStatusBuilder(EIoErrorCode::InvalidParameter)
		<< TEXT("ProjectId and OplogId are both required (got '") << ProjectId << TEXT("'/'") << OplogId << TEXT("')");
}

} // namespace anonymous

TIoStatusOr<FChunkAssignment> FChunkAssignment::FromOplog(const FString& ProjectId, const FString& OplogId)
{
	if (ProjectId.IsEmpty() || OplogId.IsEmpty())
	{
		return MissingOplogIdsStatus(ProjectId, OplogId);
	}

	// Constructed only once the ids are known to be usable: the default client connects to (and may launch) the default zenserver.
	FZenStoreHttpClient ZenStoreClient;
	return FromOplog(ZenStoreClient, ProjectId, OplogId);
}

TIoStatusOr<FChunkAssignment> FChunkAssignment::FromOplog(FZenStoreHttpClient& ZenStoreClient, const FString& ProjectId, const FString& OplogId)
{
	if (ProjectId.IsEmpty() || OplogId.IsEmpty())
	{
		return MissingOplogIdsStatus(ProjectId, OplogId);
	}

	ZenStoreClient.InitializeReadOnly(ProjectId, OplogId);
	if (!ZenStoreClient.IsConnected())
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound)
			<< TEXT("Failed to connect to Zen for ") << ProjectId << TEXT(".") << OplogId;
	}

	// One op by key: the whole oplog of a large project is over a gigabyte. The lookup reports a failed request and a
	// missing op alike.
	const TArray<TIoStatusOr<FCbObject>> Responses = ZenStoreClient.GetOplogEntries({}, {}, { FString(ChunkAssignmentOplogKey) }).Get();
	FIoHash ChunkAssignmentAttachmentHash;
	if (Responses.Num() != 1 || !Responses[0].IsOk()
		|| !TryGetChunkAssignmentAttachmentHash(Responses[0].ValueOrDie()["entry"].AsObjectView(), ChunkAssignmentAttachmentHash))
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound)
			<< TEXT("'ChunkAssignment' op not found in ") << ProjectId << TEXT(".") << OplogId;
	}

	return ReadChunkAssignment(ZenStoreClient, ChunkAssignmentAttachmentHash);
}

TIoStatusOr<FChunkAssignment> FChunkAssignment::ParseFromOplog(const FCbObject& OplogObject, UE::FZenStoreHttpClient& ZenClient)
{
	FIoHash ChunkAssignmentAttachmentHash;
	if (!TryFindChunkAssignmentAttachmentHash(OplogObject, ChunkAssignmentAttachmentHash))
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound)
			<< TEXT("'ChunkAssignment' op not found");
	}

	return ReadChunkAssignment(ZenClient, ChunkAssignmentAttachmentHash);
}

IOSTOREUTILITIES_API bool FChunkAssignment::FromCbObject(const FCbObject& AssignmentOp, FChunkAssignment& OutAssignment)
{
	for (FCbFieldView ChunkField : AssignmentOp["chunks"].AsArrayView())
	{
		FCbObjectView		ChunkObj = ChunkField.AsObjectView();
		FContainerChunk& Container = OutAssignment.Containers.AddDefaulted_GetRef();

		Container.ContainerChunkId = ChunkObj["id"].AsUInt32(MAX_uint32);
		Container.Name = FString(ChunkObj["name"].AsString());
		if (Container.Name.IsEmpty() && Container.ContainerChunkId != MAX_uint32)
		{
			// Fall back to "pakchunk<id>" when only the numeric chunk id was emitted.
			Container.Name = FString::Printf(TEXT("pakchunk%u"), Container.ContainerChunkId);
		}
		Container.EncryptionKeyGuid = FString(ChunkObj["encguid"].AsString());
		Container.EncryptionMethod = FString(ChunkObj["encmode"].AsString());
		Container.Path = FString(ChunkObj["path"].AsString());
		Container.bOnDemand = ChunkObj["ondemand"].AsBool(false);
		Container.bIsIAD = ChunkObj["iad"].AsBool(false);
		Container.IADShaderRedirectContainer = FString(ChunkObj["iadshaderredirect"].AsString());
		Container.bSigned = ChunkObj["signed"].AsBool(false);
		Container.bEncryptIndex = ChunkObj["encrypt_index"].AsBool(false);
		Container.bCompress = ChunkObj["compressed"].AsBool(false);

		for (FCbFieldView FileField : ChunkObj["files"].AsArrayView())
		{
			FCbObjectView			FileObj = FileField.AsObjectView();
			FContainerChunkFile& File = Container.Files.AddDefaulted_GetRef();

			// Every field is self-describing on the wire — read it directly, no oplog resolve.
			SetChunkIdFromField(FileObj["id"], File.ChunkId);
			File.PackageName	= FString(FileObj["pkg"].AsString());
			File.UfsPath		= FString(FileObj["ufs"].AsString());
			File.FilePath		= FString(FileObj["path"].AsString());
			File.Size			= FileObj["size"].AsUInt64(0);

			File.bCompress		= !FileObj["uncompressed"].AsBool(false);
			File.bEncrypt		= FileObj["encrypt"].AsBool(false);
			File.bRehydrate		= FileObj["rehydrate"].AsBool(false);

			ParseBulkDataLookupTable(FileObj["bulk_data_map"], File.BulkDataLookupTable);
			ParseBulkDataSegments(FileObj["bulk_data_segments"], File.BulkDataSegments);
		}
	}

	UE_LOGF(LogIoStoreChunkAssignment, Display,
		"FromCbObject: read %d container(s) from oplog",
		OutAssignment.Containers.Num());

	return true;
}

TMap<FString, TArray<FName>> FChunkAssignment::ToChunkPackageMap() const
{
	TMap<FString, TArray<FName>> Result;
	int32 UnresolvedFiles = 0;

	for (const FContainerChunk& Container : Containers)
	{
		FString ChunkName = Container.Name;
		if (ChunkName.IsEmpty())
		{
			if (Container.ContainerChunkId == MAX_uint32)
			{
				continue;
			}
			ChunkName = FString::Printf(TEXT("pakchunk%u"), Container.ContainerChunkId);
		}

		TArray<FName>& Packages = Result.FindOrAdd(ChunkName);
		for (const FContainerChunkFile& File : Container.Files)
		{
			if (File.PackageName.IsEmpty())
			{
				++UnresolvedFiles;
				continue;
			}
			Packages.Add(FName(*File.PackageName));
		}
	}

	if (UnresolvedFiles > 0)
	{
		UE_LOGF(LogIoStoreChunkAssignment, Warning,
			"ToChunkPackageMap: %d file entry(s) in 'ChunkAssignment' could not be resolved to a package",
			UnresolvedFiles);
	}

	return Result;
}

} // namespace UE::IoStore::Private
