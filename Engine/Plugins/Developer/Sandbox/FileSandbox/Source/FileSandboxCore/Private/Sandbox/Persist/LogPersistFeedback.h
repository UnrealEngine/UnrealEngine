// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Interface/IPersistFeedback.h"
#include "LogFileSandbox.h"
#include "Logging/LogMacros.h"

namespace UE::FileSandboxCore
{
class FLogPersistFeedback : public IPersistFeedback
{
public:
	
	//~ Begin IPersistFeedback Interface
	virtual void StartFile(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Verbose, TEXT("Starting persist for file '%s'"), InFilename);
	}
	virtual void HandleSuccess(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Verbose, TEXT("Persisted file '%s'"), InFilename);
	}
	virtual void HandleError_CheckoutNotAllowed(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Checkout of file '%s' from revision control was not allowed when persisting sandbox state!"), InFilename);
	}
	virtual void HandleError_Checkout(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to checkout file '%s' from revision control when persisting sandbox state!"), InFilename);
	}
	virtual void HandleError_Revert(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to revert file '%s' from revision control when persisting sandbox state!"), InFilename);
	}
	virtual void HandleError_MarkForAdd(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to add file '%s' to revision control when persisting sandbox state!"), InFilename);
	}
	virtual void HandleError_DeleteSCC(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to delete file '%s' from revision control when persisting sandbox state!"), InFilename);
	}
	virtual void HandleError_MakeWritable(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to make '%s' writeable using file system when persisting sandbox state!"), InFilename);
	}
	virtual void HandleError_MoveFile(const TCHAR* InToFilename, const TCHAR* InFromFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to move file '%s' to '%s' using file system when persisting sandbox state!"), InFromFilename, InToFilename);
	}
	virtual void HandleError_DeleteFile(const TCHAR* InFilename) override
	{
		UE_LOG(LogFileSandbox, Warning, TEXT("Failed to delete file '%s' using file system when persisting sandbox state!"), InFilename);
	}
	//~ End IPersistFeedback Interface
};
}
