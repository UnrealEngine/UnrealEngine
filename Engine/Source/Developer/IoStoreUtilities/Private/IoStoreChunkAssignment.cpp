// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreChunkAssignment.h"

#include "Containers/Map.h"
#include "IO/IoBuffer.h"
#include "IO/IoHash.h"
#include "Logging/LogMacros.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/CompactBinary.h"
#include "ZenStoreHttpClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogIoStoreChunkAssignment, Log, All);

namespace UE::IoStore::Private
{

namespace
{

// Walk the oplog and build rawHash -> (FIoChunkId, packagename) for every
// packagedata / bulkdata / files entry. The "id" field is an FCbObjectId carrying
// the 12-byte FIoChunkId; the "data" field is the FIoChunkId of the attachment.
// PackageStore builds its own ChunkInfoMap from the same three arrays — keep this
// mirror exhaustive so every chunkid IoStore can ask for resolves cleanly.
static void BuildChunkResolveMap(const FCbObject& OplogObject, TMap<FIoChunkId, FChunkResolveInfo>& OutMap)
{
	OutMap.Reserve(OplogObject["entries"].AsArrayView().Num() * 3 /* packagedata + bulkdata + files */);

	for (FCbFieldView EntryField : OplogObject["entries"].AsArrayView())
	{
		FCbObjectView	EntryObj			= EntryField.AsObjectView();
		FCbObjectView	StoreEntry			= EntryObj["packagestoreentry"].AsObjectView();
		FString			PackageName(StoreEntry["packagename"].AsString());

		auto AddChunkIds = [&OutMap, &PackageName, &EntryObj](const char* FieldName)
		{
			for (FCbFieldView FileField : EntryObj[FieldName].AsArrayView())
			{
				FCbObjectView FileObj = FileField.AsObjectView();

				FCbFieldView DataField = FileObj["data"];
				if (!DataField.HasValue())
				{
					continue;
				}

				FIoChunkId IoChunkId;
				FCbFieldView IdField = FileObj["id"];
				if (!IdField.HasValue())
				{
					continue;
				}
				IoChunkId.Set(IdField.AsObjectId().GetView());

				FChunkResolveInfo& Info = OutMap.FindOrAdd(IoChunkId);
				if (Info.PackageName.IsEmpty())
				{
					Info.PackageName = PackageName;
				}
				Info.IoChunkId = MoveTemp(IoChunkId);
			}
		};
		AddChunkIds("packagedata");
		AddChunkIds("bulkdata");
		AddChunkIds("files");
	}
}

static bool TryFindChunkAssignmentAttachmentHash(const FCbObject& OplogObject, FIoHash& OutHash)
{
	for (FCbFieldView EntryField : OplogObject["entries"].AsArrayView())
	{
		FCbObjectView EntryObj = EntryField.AsObjectView();
		if (EntryObj["key"].AsString() != UTF8TEXTVIEW("ChunkAssignment"))
		{
			continue;
		}
		FCbFieldView ValueField = EntryObj["value"];
		if (ValueField.IsBinaryAttachment() || ValueField.IsHash())
		{
			OutHash = ValueField.AsHash();
			return true;
		}
	}
	return false;
}

static void ResolveChunkIdField(
	FCbFieldView Field,
	const TMap<FIoChunkId, FChunkResolveInfo>& Resolve,
	FIoChunkId& OutChunkId,
	FString* OutPackageName)
{
	if (!Field.HasValue())
	{
		return;
	}
	FIoChunkId IoChunkId;
	IoChunkId.Set(Field.AsObjectId().GetView());
	if (const FChunkResolveInfo* Info = Resolve.Find(IoChunkId))
	{
		OutChunkId = Info->IoChunkId;
		if (OutPackageName != nullptr && OutPackageName->IsEmpty())
		{
			*OutPackageName = Info->PackageName;
		}
	}
}

static void ParseBulkDataMap(FCbFieldView Field, TArray<FBulkDataMapEntry>& Out)
{
	if (!Field.HasValue())
	{
		return;
	}
	FCbArrayView Array = Field.AsArrayView();
	Out.Reserve(Array.Num());
	for (FCbFieldView EntryField : Array)
	{
		FCbObjectView		EntryObj	= EntryField.AsObjectView();
		FBulkDataMapEntry&	Entry		= Out.AddDefaulted_GetRef();
		Entry.SerialOffset			= EntryObj["offset"].AsInt64();
		Entry.DuplicateSerialOffset	= EntryObj["duplicate_offset"].AsInt64();
		Entry.SerialSize			= EntryObj["size"].AsInt64();
		Entry.Flags					= EntryObj["flags"].AsUInt32();
		Entry.CookedIndex			= FBulkDataCookedIndex(static_cast<FBulkDataCookedIndex::ValueType>(EntryObj["cooked_index"].AsUInt32()));
	}
}

static void ParseBulkDataSegments(
	FCbFieldView Field,
	const TMap<FIoChunkId, FChunkResolveInfo>& Resolve,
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
		ResolveChunkIdField(SegObj["id"], Resolve, Segment.ChunkId, nullptr);
		Segment.Offset	= SegObj["offset"].AsUInt64();
		Segment.Size	= SegObj["size"].AsUInt64();
	}
}

} // namespace anonymous

TIoStatusOr<FChunkAssignment> FChunkAssignment::FromOplog(const FString& ProjectId, const FString& OplogId)
{
	if (ProjectId.IsEmpty() || OplogId.IsEmpty())
	{
		return FIoStatusBuilder(EIoErrorCode::InvalidParameter)
			<< TEXT("ProjectId and OplogId are both required (got '") << ProjectId << TEXT("'/'") << OplogId << TEXT("')");
	}

	FZenStoreHttpClient ZenStoreClient;
	ZenStoreClient.InitializeReadOnly(ProjectId, OplogId);
	if (!ZenStoreClient.IsConnected())
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound)
			<< TEXT("Failed to connect to Zen for ") << ProjectId << TEXT(".") << OplogId;
	}

	TIoStatusOr<FCbObject> OplogStatus = ZenStoreClient.GetOplog().Get();
	if (!OplogStatus.IsOk())
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to fetch oplog from ") << ProjectId << TEXT(".") << OplogId
			<< TEXT(": ") << OplogStatus.Status().ToString();
	}
	FCbObject OplogObject = OplogStatus.ConsumeValueOrDie();

	return ParseFromOplog(OplogObject, ZenStoreClient);
}

TIoStatusOr<FChunkAssignment> FChunkAssignment::ParseFromOplog(const FCbObject& OplogObject, UE::FZenStoreHttpClient& ZenClient)
{
	FIoHash ChunkAssignmentAttachmentHash;
	if (!TryFindChunkAssignmentAttachmentHash(OplogObject, ChunkAssignmentAttachmentHash))
	{
		return FIoStatusBuilder(EIoErrorCode::NotFound)
			<< TEXT("'ChunkAssignment' op not found");
	}

	TMap<FIoChunkId, FChunkResolveInfo> Resolve;
	BuildChunkResolveMap(OplogObject, Resolve);

	// ReadChunk transparently downloads + decompresses; the returned FIoBuffer contains the raw CbObject bytes.
	TIoStatusOr<FIoBuffer> ChunkResult = ZenClient.ReadChunk(ChunkAssignmentAttachmentHash);
	if (!ChunkResult.IsOk())
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read ChunkAssignment attachment ") << LexToString(ChunkAssignmentAttachmentHash)
			<< TEXT(": ") << ChunkResult.Status().ToString();
	}

	FIoBuffer PayloadBuffer = ChunkResult.ConsumeValueOrDie();
	FCbObject Payload(FSharedBuffer::MakeView(PayloadBuffer.GetData(), PayloadBuffer.GetSize()));

	FChunkAssignment Out;
	FromCbObject(Payload, Resolve, Out);

	return Out;
}

IOSTOREUTILITIES_API bool FChunkAssignment::FromCbObject(const FCbObject& AssignmentOp, const TMap<FIoChunkId, FChunkResolveInfo>& Resolve, FChunkAssignment& OutAssignment)
{
	int32 UnresolvedFiles = 0;
	int32 UnresolvedSamplesLogged = 0;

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
		Container.Path = FString(ChunkObj["path"].AsString());
		Container.bOnDemand = ChunkObj["ondemand"].AsBool(false);
		Container.bSigned = ChunkObj["signed"].AsBool(false);
		Container.bEncryptIndex = ChunkObj["encrypt_index"].AsBool(false);

		for (FCbFieldView FileField : ChunkObj["files"].AsArrayView())
		{
			FCbObjectView			FileObj = FileField.AsObjectView();
			FContainerChunkFile& File = Container.Files.AddDefaulted_GetRef();

			// Inline pkg/path overrides take precedence (loose files / staged-path divergence).
			FUtf8StringView PkgView = FileObj["pkg"].AsString();
			if (!PkgView.IsEmpty())
			{
				File.PackageName = FString(PkgView);
			}
			FUtf8StringView PathView = FileObj["path"].AsString();
			if (!PathView.IsEmpty())
			{
				File.FilePath = FString(PathView);
				File.UfsPath = File.FilePath;
			}

			// Resolve the FIoHash "id" to its 12-byte FIoChunkId and (if not already set) package name.
			FCbFieldView IdField = FileObj["id"];
			ResolveChunkIdField(IdField, Resolve, File.ChunkId, &File.PackageName);

			File.Size = FileObj["size"].AsUInt64(0);

			if (IdField.HasValue() && !File.ChunkId.IsValid())
			{
				++UnresolvedFiles;
				if (UnresolvedSamplesLogged < 5)
				{
					UE_LOGF(LogIoStoreChunkAssignment, Warning,
						"FromCbObject: hash %ls (file '%ls') has no matching packagedata/bulkdata/files entry in oplog",
						*LexToString(IdField.AsHash()), *File.UfsPath);
					++UnresolvedSamplesLogged;
				}
			}

			ParseBulkDataMap(FileObj["bulk_data_map"], File.BulkDataMap);
			ParseBulkDataSegments(FileObj["bulk_data_segments"], Resolve, File.BulkDataSegments);
		}
	}

	if (UnresolvedFiles > 0)
	{
		UE_LOGF(LogIoStoreChunkAssignment, Warning,
			"FromCbObject: %d file entry(s) in 'ChunkAssignment' have no id/pkg/path",
			UnresolvedFiles);
	}

	UE_LOGF(LogIoStoreChunkAssignment, Display,
		"FromCbObject: read %d container(s) from oplog",
		OutAssignment.Containers.Num());

	return true;
}

} // namespace UE::IoStore::Private
