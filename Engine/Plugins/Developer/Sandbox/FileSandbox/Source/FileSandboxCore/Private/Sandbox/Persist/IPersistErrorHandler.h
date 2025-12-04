// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UnrealTemplate.h"

namespace UE::FileSandboxCore
{
/** Handles error that can occur during persist. */
class IPersistErrorHandler
{
public:

	virtual void HandleError_CheckoutNotAllowed(const TCHAR* InFilename) = 0;
	virtual void HandleError_Checkout(const TCHAR* InFilename) = 0;
	virtual void HandleError_Revert(const TCHAR* InFilename) = 0;
	virtual void HandleError_MarkForAdd(const TCHAR* InFilename) = 0;
	virtual void HandleError_DeleteSCC(const TCHAR* InFilename) = 0;
	
	virtual void HandleError_MakeWritable(const TCHAR* InFilename) = 0;
	virtual void HandleError_MoveFile(const TCHAR* InToFilename, const TCHAR* InFromFilename) = 0;
	virtual void HandleError_DeleteFile(const TCHAR* InFilename) = 0;

	virtual ~IPersistErrorHandler() = default;
};
}

