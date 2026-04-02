// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Experimental/UnifiedError/UnifiedError.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "IO/IoChunkId.h"
#include "IO/IoStatus.h"
#include "IO/IoStoreOnDemand.h"
#include "Templates/ValueOrError.h"

#define UE_API IOSTOREONDEMANDCORE_API

////////////////////////////////////////////////////////////////////////////////
UE_DECLARE_ERROR_MODULE(UE_API, IoStoreOnDemand);

UE_DECLARE_ERROR_ONEPARAM(UE_API,	HttpError,							1,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "HttpError", "HTTP error ({StatusCode})"), uint32, StatusCode, 0);
UE_DECLARE_ERROR(UE_API,			ChunkMissingError,					2,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "ChunkMissingError", "Chunk missing error"));
UE_DECLARE_ERROR(UE_API,			ChunkHashError,						3,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "ChunkHashError", "Chunk hash mismatch error"));
UE_DECLARE_ERROR(UE_API,			InstallCacheFlushError,				4,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheFlushError", "Failed to flush pending data to install cache."));
UE_DECLARE_ERROR(UE_API,			InstallCacheFlushLastAccessError,	5,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheFlushLastAccessError", "Failed to flush last access timestamp(s) to journal."));
UE_DECLARE_ERROR(UE_API,			InstallCachePurgeError,				6,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCachePurgeError", "Failed to purge unreferenced cache block(s) from the install cache."));
UE_DECLARE_ERROR(UE_API,			InstallCacheDefragError,			7,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheDefragError", "Failed to defrag the install cache."));
UE_DECLARE_ERROR(UE_API,			InstallCacheVerificationError,		8,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheVerificationError", "Verification of installed install cache data failed."));
UE_DECLARE_ERROR(UE_API,			CasError,							9,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "CasError", "Cas error"));
UE_DECLARE_ERROR(UE_API,			CasJournalError,					10,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "CasJournalError", "Cas journal error"));
UE_DECLARE_ERROR(UE_API,			CasSnapshotError,					11,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "CasSnapshotError", "Cas snapshot error"));
UE_DECLARE_ERROR_ONEPARAM(UE_API,	InstallerCacheFullError,			12, IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallerCacheFullError", "{CasType} Cache full error"), UE::IoStore::EOnDemandInstallCasType, CasType, UE::IoStore::EOnDemandInstallCasType::None);
UE_DECLARE_ERROR(UE_API,			InstallReplayLoadError,				13, IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallReplayLoadError", "Failed to load install replay"));
UE_DECLARE_ERROR(UE_API,			InstallReplaySaveError,				14, IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallReplaySaveError", "Failed to save install replay"));
UE_DECLARE_ERROR(UE_API,			DownloadRequired,					15, IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "DownloadRequired", "DoNotDownload flag specified when download required"));

////////////////////////////////////////////////////////////////////////////////
namespace UE::IoStore
{

using FResult = TValueOrError<void, UE::UnifiedError::FError>;

template <typename ResultType>
using TResult = TValueOrError<ResultType, UE::UnifiedError::FError>;

} // namespace UE::IoStore

////////////////////////////////////////////////////////////////////////////////
namespace UE::UnifiedError::IoStoreOnDemand
{

enum class ECasErrorCode : uint32
{
	None,
	InitializeFailed,
	VerifyFailed,
	ReadBlockFailed,
	WriteBlockFailed,
	DeleteBlockFailed,
	CreateJournalFailed,
	ReplayJournalFailed,
	CommitJournalFailed,
	CreateSnapshotFailed,
	LoadSnapshotFailed,
	SaveSnapshotFailed,
	OpenMappedFailed,
};

inline const TCHAR* ToString(ECasErrorCode Code)
{
	switch (Code)
	{
		case ECasErrorCode::None:
			return TEXT("None");
		case ECasErrorCode::InitializeFailed:
			return TEXT("InitializeFailed");
		case ECasErrorCode::VerifyFailed:
			return TEXT("VerifyFailed");
		case ECasErrorCode::ReadBlockFailed:
			return TEXT("ReadBlockFailed");
		case ECasErrorCode::WriteBlockFailed:
			return TEXT("WriteBlockFailed");
		case ECasErrorCode::DeleteBlockFailed:
			return TEXT("DeleteBlockFailed");
		case ECasErrorCode::CreateJournalFailed:
			return TEXT("CreateJournalFailed");
		case ECasErrorCode::ReplayJournalFailed:
			return TEXT("ReplayJournalFailed");
		case ECasErrorCode::CommitJournalFailed:
			return TEXT("CommitJournalFailed");
		case ECasErrorCode::CreateSnapshotFailed:
			return TEXT("CreateSnapshotFailed");
		case ECasErrorCode::LoadSnapshotFailed:
			return TEXT("LoadSnapshotFailed");
		case ECasErrorCode::SaveSnapshotFailed:
			return TEXT("SaveSnapshotFailed");
		case ECasErrorCode::OpenMappedFailed:
			return TEXT("OpenMappedFailed");
		default:
			return TEXT("<InvalidErrorCode>");
	};
}

struct FCasErrorContext
{
	ECasErrorCode		ErrorCode = ECasErrorCode::None;
	EIoErrorCode		IoErrorCode = EIoErrorCode::Unknown;
	FString				ErrorMessage;
	FFileSystemError	FileSystemError;
	uint32				SystemErrorCode = 0;
	UE::IoStore::EOnDemandInstallCasType CasType	= UE::IoStore::EOnDemandInstallCasType::None;
};

template <typename ResultType>
inline UE::IoStore::TResult<ResultType> MakeCasError(
	UE::IoStore::EOnDemandInstallCasType CasType,
	ECasErrorCode ErrorCode,
	EIoErrorCode IoErrorCode,
	FString&& ErrorMessage,
	FFileSystemError&& FileSystemError = FFileSystemError(FString()),
	uint32 SystemErrorCode = FPlatformMisc::GetLastError())
{
	return MakeError(CasError::MakeError(FCasErrorContext
	{
		.ErrorCode			= ErrorCode,
		.IoErrorCode		= IoErrorCode,
		.ErrorMessage		= MoveTemp(ErrorMessage),
		.FileSystemError	= MoveTemp(FileSystemError),
		.SystemErrorCode	= SystemErrorCode,
		.CasType			= CasType
	}, UE::UnifiedError::EDetailFilter::All));
}

inline UE::IoStore::FResult MakeJournalError(
	ECasErrorCode ErrorCode,
	EIoErrorCode IoErrorCode,
	FString&& ErrorMessage,
	FFileSystemError&& FileSystemError = FFileSystemError(FString()),
	uint32 SystemErrorCode = FPlatformMisc::GetLastError())
{
	return MakeError(CasJournalError::MakeError(FCasErrorContext
	{
		.ErrorCode			= ErrorCode,
		.IoErrorCode		= IoErrorCode,
		.ErrorMessage		= MoveTemp(ErrorMessage),
		.FileSystemError	= MoveTemp(FileSystemError),
		.SystemErrorCode	= SystemErrorCode
	}, UE::UnifiedError::EDetailFilter::All));
}

template <typename ResultType>
inline UE::IoStore::TResult<ResultType> MakeSnapshotError(
	ECasErrorCode ErrorCode,
	EIoErrorCode IoErrorCode,
	FString&& ErrorMessage,
	FFileSystemError&& FileSystemError = FFileSystemError(FString()),
	uint32 SystemErrorCode = FPlatformMisc::GetLastError())
{
	using namespace UE::UnifiedError;
	using namespace UE::UnifiedError::IoStoreOnDemand;

	return MakeError(CasSnapshotError::MakeError(FCasErrorContext
	{
		.ErrorCode			= ErrorCode,
		.IoErrorCode		= IoErrorCode,
		.ErrorMessage		= MoveTemp(ErrorMessage),
		.FileSystemError	= MoveTemp(FileSystemError),
		.SystemErrorCode	= SystemErrorCode,
	}, UE::UnifiedError::EDetailFilter::All));
}

template <typename ResultType>
inline UE::IoStore::TResult<ResultType> MakeSnapshotError(
	ECasErrorCode ErrorCode,
	EIoErrorCode IoErrorCode,
	FString&& ErrorMessage,
	uint32 SystemErrorCode)
{
	using namespace UE::UnifiedError;
	using namespace UE::UnifiedError::IoStoreOnDemand;

	return MakeError(CasSnapshotError::MakeError(FCasErrorContext
	{
		.ErrorCode			= ErrorCode,
		.IoErrorCode		= IoErrorCode,
		.ErrorMessage		= MoveTemp(ErrorMessage),
		.FileSystemError	= FFileSystemError(FString()),
		.SystemErrorCode	= SystemErrorCode,
	}, UE::UnifiedError::EDetailFilter::All));
}

struct FChunkMissingErrorContext
{
	TArray<FIoChunkId> ChunkIds;
	int32 DiscoveredChunksCount;
};

struct FChunkHashMismatchErrorContext
{
	FIoChunkId	ChunkId;
	FIoHash		ExpectedHash;
	FIoHash		ActualHash;
	UE::IoStore::EOnDemandInstallCasType CasType = UE::IoStore::EOnDemandInstallCasType::None;
};

struct FInstallCacheErrorContext
{
	FIoStatus		IoError = FIoStatus(EIoErrorCode::Unknown);
	const TCHAR*	CasType = nullptr;
	uint64			MaxCacheSize = 0;
	uint64			CacheSize = 0;
	uint64			RequestedSize = 0;
	uint64			DiskTotalBytes = 0;
	uint64			DiskFreeBytes = 0;
	uint32			LineNo = uint32(__builtin_LINE());
	bool			bDiskQuerySucceeded = false;
};

struct FVerificationErrorContext
{
	uint32	CorruptChunkCount = 0;
	uint32	MissingChunkCount = 0;
	uint32	ReadErrorCount = 0;
};

} // namespace UE::UnifiedError::IoStoreOnDemand

////////////////////////////////////////////////////////////////////////////////
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FCasErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FCasErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(UTF8TEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FCasErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(UTF8TEXTVIEW("$format"), TEXT("({CasType} CAS - {ErrorCodeText}: {ErrorMessage} [FileSystemError: {FileSystemError}])"));
	Writer.AddInteger(UTF8TEXTVIEW("ErrorCode"), uint32(Ctx.ErrorCode));
	Writer.AddString(UTF8TEXTVIEW("ErrorCodeText"), ToString(Ctx.ErrorCode));
	Writer.AddInteger(UTF8TEXTVIEW("IoErrorCode"), uint32(Ctx.IoErrorCode));
	Writer.AddInteger(UTF8TEXTVIEW("SystemErrorCode"), Ctx.SystemErrorCode);
	Writer.AddString(UTF8TEXTVIEW("IoErrorCodeText"), GetIoErrorText(Ctx.IoErrorCode));
	Writer.AddString(UTF8TEXTVIEW("ErrorMessage"), Ctx.ErrorMessage);
	Writer.AddString(UTF8TEXTVIEW("CasType"), LexToString(Ctx.CasType));

	TUtf8StringBuilder<512> StringBuilder;
	StringBuilder << Ctx.FileSystemError;
	Writer.AddString(UTF8TEXTVIEW("FileSystemError"), StringBuilder);

	Writer.EndObject();
}


UE_API void SerializeForLog(FCbWriter& Writer, const FIoChunkId& ChunkId);

////////////////////////////////////////////////////////////////////////////////
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FChunkMissingErrorContext);
UE_API void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FChunkMissingErrorContext& Ctx);

////////////////////////////////////////////////////////////////////////////////
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FChunkHashMismatchErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FChunkHashMismatchErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(UTF8TEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FChunkHashMismatchErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(UTF8TEXTVIEW("$format"), TEXT("({CasType} CAS - ChunkId: {ChunkId}, ExpectedHash: {ExpectedHash}, ActualHash: {ActualHash})"));
	Writer.AddString(UTF8TEXTVIEW("ChunkId"), LexToString(Ctx.ChunkId));
	Writer.AddString(UTF8TEXTVIEW("ExpectedHash"), LexToString(Ctx.ExpectedHash));
	Writer.AddString(UTF8TEXTVIEW("ActualHash"), LexToString(Ctx.ActualHash));
	Writer.AddString(UTF8TEXTVIEW("CasType"), LexToString(Ctx.CasType));
	Writer.EndObject();
}
////////////////////////////////////////////////////////////////////////////////
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FInstallCacheErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FInstallCacheErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(UTF8TEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FInstallCacheErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(UTF8TEXTVIEW("$format"), TEXT("({ErrorMessage})"));
	Writer.AddString(UTF8TEXTVIEW("CasType"), Ctx.CasType);
	Writer.AddInteger(UTF8TEXTVIEW("ErrorCode"), int32(Ctx.IoError.GetErrorCode()));
	Writer.AddString(UTF8TEXTVIEW("ErrorMessage"), Ctx.IoError.ToString());
	Writer.AddInteger(UTF8TEXTVIEW("SystemErrorCode"), int32(Ctx.IoError.GetSystemErrorCode()));
	Writer.AddInteger(UTF8TEXTVIEW("MaxCacheSize"), Ctx.MaxCacheSize);
	Writer.AddInteger(UTF8TEXTVIEW("CacheSize"), Ctx.CacheSize);
	Writer.AddInteger(UTF8TEXTVIEW("RequestedSize"), Ctx.RequestedSize);
	Writer.AddInteger(UTF8TEXTVIEW("DiskTotalBytes"), Ctx.DiskTotalBytes);
	Writer.AddInteger(UTF8TEXTVIEW("DiskFreeBytes"), Ctx.DiskFreeBytes);
	Writer.AddInteger(UTF8TEXTVIEW("LineNo"), uint32(Ctx.LineNo));
	Writer.EndObject();
}
////////////////////////////////////////////////////////////////////////////////
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FVerificationErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FVerificationErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(UTF8TEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FVerificationErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(UTF8TEXTVIEW("$format"), TEXT("(CorruptChunkCount: {CorruptChunkCount}, MissingChunkCount: {MissingChunkCount}, ReadErrorCount: {ReadErrorCount})"));
	Writer.AddInteger(UTF8TEXTVIEW("CorruptChunkCount"), Ctx.CorruptChunkCount);
	Writer.AddInteger(UTF8TEXTVIEW("MissingChunkCount"), Ctx.MissingChunkCount);
	Writer.AddInteger(UTF8TEXTVIEW("ReadErrorCount"), Ctx.ReadErrorCount);
	Writer.EndObject();
}

#undef UE_API
