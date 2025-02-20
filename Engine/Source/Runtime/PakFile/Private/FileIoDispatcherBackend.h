// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoDispatcherBackend.h"
#include "IO/IoStatus.h"
#include "Misc/AES.h"

struct FIoContainerHeader;

namespace UE::IoStore
{

class IFileIoDispatcherBackend
	: public IIoDispatcherBackend
{
public:
	virtual ~IFileIoDispatcherBackend() = default;

	virtual TIoStatusOr<FIoContainerHeader> Mount(const TCHAR* TocPath, int32 Order, const FGuid& EncryptionKeyGuid, const FAES::FAESKey& EncryptionKey) = 0;
	virtual bool							Unmount(const TCHAR* TocPath) = 0;
	virtual void							ReopenAllFileHandles() = 0;
};

TSharedPtr<IFileIoDispatcherBackend> MakeFileIoDispatcherBackend();

} // namespace UE::IoStore
