// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Experimental/IO/IoStatusError.h"
#include "IO/IoStatus.h"
#include "Containers/AnsiString.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"

UE_DEFINE_ERROR_MODULE(UE::IoStore);

UE_DEFINE_ERROR(UE::IoStore, Unknown);
UE_DEFINE_ERROR(UE::IoStore, InvalidCode);
UE_DEFINE_ERROR(UE::IoStore, Cancelled);
UE_DEFINE_ERROR(UE::IoStore, FileOpenFailed);
UE_DEFINE_ERROR(UE::IoStore, FileNotOpen);
UE_DEFINE_ERROR(UE::IoStore, ReadError);
UE_DEFINE_ERROR(UE::IoStore, WriteError);
UE_DEFINE_ERROR(UE::IoStore, NotFound);
UE_DEFINE_ERROR(UE::IoStore, CorruptToc);
UE_DEFINE_ERROR(UE::IoStore, UnknownChunkID);
UE_DEFINE_ERROR(UE::IoStore, InvalidParameter);
UE_DEFINE_ERROR(UE::IoStore, SignatureError);
UE_DEFINE_ERROR(UE::IoStore, InvalidEncryptionKey);
UE_DEFINE_ERROR(UE::IoStore, CompressionError);
UE_DEFINE_ERROR(UE::IoStore, PendingFork);
UE_DEFINE_ERROR(UE::IoStore, PendingEncryptionKey);
UE_DEFINE_ERROR(UE::IoStore, Disabled);
UE_DEFINE_ERROR(UE::IoStore, NotInstalled);
UE_DEFINE_ERROR(UE::IoStore, PendingHostGroup);
UE_DEFINE_ERROR(UE::IoStore, Timeout);
UE_DEFINE_ERROR(UE::IoStore, DeleteError);
UE_DEFINE_ERROR(UE::IoStore, OutOfDiskSpace);
UE_DEFINE_ERROR(UE::IoStore, FileSeekFailed);
UE_DEFINE_ERROR(UE::IoStore, FileFlushFailed);
UE_DEFINE_ERROR(UE::IoStore, FileMoveFailed);
UE_DEFINE_ERROR(UE::IoStore, FileCloseFailed);
UE_DEFINE_ERROR(UE::IoStore, FileCorrupt);
UE_DEFINE_ERROR(UE::IoStore, HttpReadError);
UE_DEFINE_ERROR(UE::IoStore, FileHandleOpen);
UE_DEFINE_ERROR(UE::IoStore, PendingDelete);

UE_DEFINE_ERROR_CONTEXT(UE::IoStore, ErrorMessageContext);

namespace UE::IoStore
{
	UE::UnifiedError::FError ConvertError(EIoErrorCode ErrorCode)
	{
		switch (ErrorCode)
		{
		default:
			ensureMsgf(false, TEXT("Unhandled IoStatus code %d: Make sure all status codes have a matching UE_DECLARE_ERROR declaration"), (int32)ErrorCode);
		case EIoErrorCode::Ok:
		case EIoErrorCode::Unknown:
			return UE::IoStore::Unknown();
		case EIoErrorCode::InvalidCode:
			return UE::IoStore::InvalidCode();
		case EIoErrorCode::Cancelled:
			return UE::IoStore::Cancelled();
		case EIoErrorCode::FileOpenFailed:
			return UE::IoStore::FileOpenFailed();
		case EIoErrorCode::FileNotOpen:
			return UE::IoStore::FileNotOpen();
		case EIoErrorCode::ReadError:
			return UE::IoStore::ReadError();
		case EIoErrorCode::WriteError:
			return UE::IoStore::WriteError();
		case EIoErrorCode::NotFound:
			return UE::IoStore::NotFound();
		case EIoErrorCode::CorruptToc:
			return UE::IoStore::CorruptToc();
		case EIoErrorCode::UnknownChunkID:
			return UE::IoStore::UnknownChunkID();
		case EIoErrorCode::InvalidParameter:
			return UE::IoStore::InvalidParameter();
		case EIoErrorCode::SignatureError:
			return UE::IoStore::SignatureError();
		case EIoErrorCode::InvalidEncryptionKey:
			return UE::IoStore::InvalidEncryptionKey();
		case EIoErrorCode::CompressionError:
			return UE::IoStore::CompressionError();
		case EIoErrorCode::PendingFork:
			return UE::IoStore::PendingFork();
		case EIoErrorCode::PendingEncryptionKey:
			return UE::IoStore::PendingEncryptionKey();
		case EIoErrorCode::Disabled:
			return UE::IoStore::Disabled();
		case EIoErrorCode::NotInstalled:
			return UE::IoStore::NotInstalled();
		case EIoErrorCode::PendingHostGroup:
			return UE::IoStore::PendingHostGroup();
		case EIoErrorCode::Timeout:
			return UE::IoStore::Timeout();
		case EIoErrorCode::DeleteError:
			return UE::IoStore::DeleteError();
		case EIoErrorCode::OutOfDiskSpace:
			return UE::IoStore::OutOfDiskSpace();
		case EIoErrorCode::FileSeekFailed:
			return UE::IoStore::FileSeekFailed();
		case EIoErrorCode::FileFlushFailed:
			return UE::IoStore::FileFlushFailed();
		case EIoErrorCode::FileMoveFailed:
			return UE::IoStore::FileMoveFailed();
		case EIoErrorCode::FileCloseFailed:
			return UE::IoStore::FileCloseFailed();
		case EIoErrorCode::FileCorrupt:
			return UE::IoStore::FileCorrupt();
		case EIoErrorCode::HttpReadError:
			return UE::IoStore::HttpReadError();
		case EIoErrorCode::FileHandleOpen:
			return UE::IoStore::FileHandleOpen();
		case EIoErrorCode::PendingDelete:
			return UE::IoStore::PendingDelete();
		}
	}

	UE::UnifiedError::FError ConvertError(const FIoStatus& Status)
	{
		UE::UnifiedError::FError Error = ConvertError(Status.GetErrorCode());

		const TCHAR* ErrorMessage = Status.GetErrorMessage();
		if (ErrorMessage)
		{
			Error.PushErrorContext(UE::IoStore::FErrorMessageContext{ ErrorMessage }, 
				UE::UnifiedError::EDetailFilter::Default | 
				UE::UnifiedError::EDetailFilter::IncludeInLogMessage);
		}

		return Error;
	}
}