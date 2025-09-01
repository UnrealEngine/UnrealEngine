// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Experimental/UnifiedError/UnifiedError.h"
#include "Experimental/UnifiedError/CoreErrorTypes.h"
#include "IO/IoChunkId.h"
#include "IO/IoStatus.h"
#include "Templates/ValueOrError.h"

#define UE_API IOSTOREONDEMANDCORE_API

UE_DECLARE_ERROR_MODULE(UE_API, IoStoreOnDemand);

UE_DECLARE_ERROR_ONEPARAM(UE_API,	HttpError,							2,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "HttpError", "HTTP error ({StatusCode})"), uint32, StatusCode, 0);
UE_DECLARE_ERROR(UE_API,			ChunkMissingError,					3,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "ChunkMissingError", "Chunk missing error"));
UE_DECLARE_ERROR(UE_API,			ChunkHashError,						4,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "ChunkHashError", "Chunk hash mismatch error"));
UE_DECLARE_ERROR(UE_API,			InstallCacheFlushError,				5,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheFlushError", "Failed to flush pending data to install cache."));
UE_DECLARE_ERROR(UE_API,			InstallCacheFlushLastAccessError,	6,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheFlushLastAccessError", "Failed to flush last access timestamp(s) to journal."));
UE_DECLARE_ERROR(UE_API,			InstallCachePurgeError,				7,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCachePurgeError", "Failed to purge unreferenced cache block(s) from the install cache."));
UE_DECLARE_ERROR(UE_API,			InstallCacheDefragError,			8,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheDefragError", "Failed to defrag the install cache."));
UE_DECLARE_ERROR(UE_API,			InstallCacheVerificationError,		9,	IoStoreOnDemand, NSLOCTEXT("IoStoreOnDemand", "InstallCacheVerificationError", "Verification of installed install cache data failed."));

namespace UE::UnifiedError::IoStoreOnDemand
{

struct FChunkMissingErrorContext
{
	TArray<FIoChunkId> ChunkIds;
};

struct FChunkHashMismatchErrorContext
{
	FIoChunkId	ChunkId;
	FIoHash		ExpectedHash;
	FIoHash		ActualHash;
};

struct FIoErrorContext
{
	FIoStatus Status;
};

enum class EErrorCategory
{
	None = 0,
	Cas,
	Journal,
	Logical
};

inline const TCHAR* ToString(EErrorCategory Category)
{
	switch (Category)
	{
		case EErrorCategory::None:
			return TEXT("None");
		case EErrorCategory::Cas:
			return TEXT("Cas");
		case EErrorCategory::Journal:
			return TEXT("Journal");
		case EErrorCategory::Logical:
			return TEXT("Logical");
		default:
			return TEXT("Unknown");
	}
};

struct FInstallCacheErrorContext
{
	FIoStatus		Error = FIoStatus(EIoErrorCode::Unknown);
	uint64			MaxCacheSize = 0;
	uint64			CacheSize = 0;
	uint64			DiskTotalBytes = 0;
	uint64			DiskFreeBytes = 0;
	EErrorCategory	ErrorCategory = EErrorCategory::None;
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
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FChunkMissingErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FChunkMissingErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FChunkMissingErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(MissingCount: {MissingCount})"));
	Writer.AddInteger(ANSITEXTVIEW("MissingCount"), Ctx.ChunkIds.Num());
	//Writer.BeginArray(TEXT("ChunkIds"));
	//Writer.EndArray();
	Writer.EndObject();
}
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FChunkHashMismatchErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FChunkHashMismatchErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FChunkHashMismatchErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(ChunkId: {ChunkId})"));
	Writer.AddString(ANSITEXTVIEW("ChunkId"), LexToString(Ctx.ChunkId));
	Writer.AddString(ANSITEXTVIEW("ExpectedHash"), LexToString(Ctx.ExpectedHash));
	Writer.AddString(ANSITEXTVIEW("ActualHash"), LexToString(Ctx.ActualHash));
	Writer.EndObject();
}
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FIoErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FIoErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FIoErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(Status: {Status})"));
	Writer.AddString(ANSITEXTVIEW("Status"), Ctx.Status.ToString());
	Writer.EndObject();
}
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FInstallCacheErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FInstallCacheErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FInstallCacheErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(Category: {ErrorCategoryText}, ErrorCode: {ErrorCodeText}, SystemErrorCode: {SystemErrorCode}, ErrorMessage: {ErrorMessage})"));
	Writer.AddInteger(ANSITEXTVIEW("ErrorCategory"), int32(Ctx.ErrorCategory));
	Writer.AddString(ANSITEXTVIEW("ErrorCategoryText"), ToString(Ctx.ErrorCategory));
	Writer.AddInteger(ANSITEXTVIEW("ErrorCode"), int32(Ctx.Error.GetErrorCode()));
	Writer.AddString(ANSITEXTVIEW("ErrorCodeText"), GetIoErrorText(Ctx.Error.GetErrorCode()));
	Writer.AddString(ANSITEXTVIEW("ErrorMessage"), Ctx.Error.ToString());
	Writer.AddInteger(ANSITEXTVIEW("SystemErrorCode"), int32(Ctx.Error.GetSystemErrorCode()));
	Writer.AddInteger(ANSITEXTVIEW("MaxCacheSize"), Ctx.MaxCacheSize);
	Writer.AddInteger(ANSITEXTVIEW("CacheSize"), Ctx.CacheSize);
	Writer.AddInteger(ANSITEXTVIEW("DiskTotalBytes"), Ctx.DiskTotalBytes);
	Writer.AddInteger(ANSITEXTVIEW("DiskFreeBytes"), Ctx.DiskFreeBytes);
	Writer.AddInteger(ANSITEXTVIEW("LineNo"), uint32(Ctx.LineNo));
	Writer.EndObject();
}
UE_DECLARE_ERRORSTRUCT_FEATURES(IoStoreOnDemand, FVerificationErrorContext);
inline void SerializeForLog(FCbWriter& Writer, const UE::UnifiedError::IoStoreOnDemand::FVerificationErrorContext& Ctx)
{
	Writer.BeginObject();
	Writer.AddString(ANSITEXTVIEW("$type"), TErrorStructFeatures<UE::UnifiedError::IoStoreOnDemand::FVerificationErrorContext>::GetErrorContextTypeNameAsString());
	Writer.AddString(ANSITEXTVIEW("$format"), TEXT("(CorruptChunkCount: {CorruptChunkCount}, MissingChunkCount: {MissingChunkCount}, ReadErrorCount: {ReadErrorCount})"));
	Writer.AddInteger(ANSITEXTVIEW("CorruptChunkCount"), Ctx.CorruptChunkCount);
	Writer.AddInteger(ANSITEXTVIEW("MissingChunkCount"), Ctx.MissingChunkCount);
	Writer.AddInteger(ANSITEXTVIEW("ReadErrorCount"), Ctx.ReadErrorCount);
	Writer.EndObject();
}

namespace UE::IoStore
{

using FResult = TValueOrError<void, UE::UnifiedError::FError>;

} // namespace UE::IoStore

#undef UE_API
