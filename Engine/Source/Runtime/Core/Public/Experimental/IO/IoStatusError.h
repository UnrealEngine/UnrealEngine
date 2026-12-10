// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Experimental/UnifiedError/UnifiedError.h"
#include "IO/IoStatus.h"

#define UE_API CORE_API

class FIoStatus;

UE_DECLARE_ERROR_MODULE(UE_API, UE::IoStore);

UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::Unknown, 				Unknown, 				"EIoErrorCode::Unknown");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::InvalidCode, 			InvalidCode, 			"EIoErrorCode::InvalidCode");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::Cancelled, 				Cancelled, 				"EIoErrorCode::Cancelled");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileOpenFailed, 		FileOpenFailed, 		"EIoErrorCode::FileOpenFailed");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileNotOpen, 			FileNotOpen, 			"EIoErrorCode::FileNotOpen");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::ReadError, 				ReadError, 				"EIoErrorCode::ReadError");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::WriteError, 			WriteError, 			"EIoErrorCode::WriteError");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::NotFound, 				NotFound, 				"EIoErrorCode::NotFound");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::CorruptToc, 			CorruptToc, 			"EIoErrorCode::CorruptToc");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::UnknownChunkID, 		UnknownChunkID, 		"EIoErrorCode::UnknownChunkID");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::InvalidParameter, 		InvalidParameter, 		"EIoErrorCode::InvalidParameter");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::SignatureError, 		SignatureError, 		"EIoErrorCode::SignatureError");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::InvalidEncryptionKey, 	InvalidEncryptionKey, 	"EIoErrorCode::InvalidEncryptionKey");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::CompressionError, 		CompressionError, 		"EIoErrorCode::CompressionError");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::PendingFork, 			PendingFork, 			"EIoErrorCode::PendingFork");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::PendingEncryptionKey, 	PendingEncryptionKey, 	"EIoErrorCode::PendingEncryptionKey");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::Disabled, 				Disabled, 				"EIoErrorCode::Disabled");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::NotInstalled, 			NotInstalled, 			"EIoErrorCode::NotInstalled");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::PendingHostGroup, 		PendingHostGroup, 		"EIoErrorCode::PendingHostGroup");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::Timeout, 				Timeout, 				"EIoErrorCode::Timeout");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::DeleteError, 			DeleteError, 			"EIoErrorCode::DeleteError");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::OutOfDiskSpace, 		OutOfDiskSpace, 		"EIoErrorCode::OutOfDiskSpace");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileSeekFailed, 		FileSeekFailed, 		"EIoErrorCode::FileSeekFailed");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileFlushFailed, 		FileFlushFailed, 		"EIoErrorCode::FileFlushFailed");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileMoveFailed, 		FileMoveFailed, 		"EIoErrorCode::FileMoveFailed");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileCloseFailed, 		FileCloseFailed, 		"EIoErrorCode::FileCloseFailed");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileCorrupt, 			FileCorrupt, 			"EIoErrorCode::FileCorrupt");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::HttpReadError, 			HttpReadError, 			"EIoErrorCode::HttpReadError");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::FileHandleOpen,			FileHandleOpen,			"EIoErrorCode::FileHandleOpen");
UE_DECLARE_ERROR(UE_API, UE::IoStore, EIoErrorCode::PendingDelete,			PendingDelete,			"EIoErrorCode::PendingDelete");

UE_DECLARE_ERROR_CONTEXT(UE_API, UE::IoStore, ErrorMessageContext,	"({ErrorMessage})",	(FUtf8String, ErrorMessage));

namespace UE::IoStore
{
	UE_API UE::UnifiedError::FError ConvertError(EIoErrorCode ErrorCode);
	UE_API UE::UnifiedError::FError ConvertError(const FIoStatus& Status);
}

#undef UE_API
