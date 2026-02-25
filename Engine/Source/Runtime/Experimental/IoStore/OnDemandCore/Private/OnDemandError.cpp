// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/OnDemandError.h"
#include "IO/IoDispatcherInternal.h"

UE_DEFINE_ERROR_MODULE(IoStoreOnDemand);
UE_DEFINE_ERROR(HttpError, IoStoreOnDemand);
UE_DEFINE_ERROR(ChunkMissingError, IoStoreOnDemand);
UE_DEFINE_ERROR(ChunkHashError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallCacheFlushError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallCacheFlushLastAccessError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallCachePurgeError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallCacheDefragError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallCacheVerificationError, IoStoreOnDemand);
UE_DEFINE_ERROR(CasError, IoStoreOnDemand);
UE_DEFINE_ERROR(CasJournalError, IoStoreOnDemand);
UE_DEFINE_ERROR(CasSnapshotError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallerCacheFullError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallReplayLoadError, IoStoreOnDemand);
UE_DEFINE_ERROR(InstallReplaySaveError, IoStoreOnDemand);
UE_DEFINE_ERROR(DownloadRequired, IoStoreOnDemand);

namespace UE::UnifiedError::IoStore
{
} // namespace UE::UnifiedError::IoStore

////////////////////////////////////////////////////////////////////////////////
void SerializeForLog(FCbWriter& Writer, const FIoChunkId& ChunkId)
{
	TUtf8StringBuilder<256> Sb;
	FUtf8StringView ContainerName;
	FUtf8StringView Filename = FIoDispatcherInternal::GetFilename(ChunkId, Sb, ContainerName);

	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), ANSITEXTVIEW("FIoChunkId"));
	if (Filename.IsEmpty())
	{
		Writer.AddString(ANSITEXTVIEW("$format"), TEXT("{ChunkId}"));
	}
	else
	{
		Writer.AddString(ANSITEXTVIEW("$format"), TEXT("({Filename}:{ContainerName}:{ChunkId})"));
		Writer.AddString(ANSITEXTVIEW("Filename"), Filename);
		Writer.AddString(ANSITEXTVIEW("ContainerName"), ContainerName);
	}
	Writer.AddString(ANSITEXTVIEW("ChunkId"), LexToString(ChunkId));
	Writer.EndObject();
}

////////////////////////////////////////////////////////////////////////////////
void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FChunkMissingErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FChunkMissingErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(DiscoveredCount: {DiscoveredCount}, MissingCount: {MissingCount}, MissingChunkIds: [{ChunkIds}])"));
	Writer.AddInteger(ANSITEXTVIEW("MissingCount"), Ctx.ChunkIds.Num());
	Writer.AddInteger(ANSITEXTVIEW("DiscoveredCount"), Ctx.DiscoveredChunksCount);

	Writer.BeginArray(ANSITEXTVIEW("ChunkIds"));
	for (const auto& ChunkId : Ctx.ChunkIds)
	{
		SerializeForLog(Writer, ChunkId);
	}
	Writer.EndArray();
	Writer.EndObject();
}
