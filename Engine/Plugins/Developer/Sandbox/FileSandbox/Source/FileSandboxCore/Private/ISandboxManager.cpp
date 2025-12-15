// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISandboxManager.h"

#include "Interface/ISandboxLock.h"
#include "Types/Manager/DeleteSandboxByDirectoryArgs.h"
#include "Types/Manager/DeleteSandboxByNameArgs.h"
#include "Types/Manager/DeleteSandboxResult.h"
#include "Types/Manager/LoadSandboxByDirectoryArgs.h"
#include "Types/Manager/LoadSandboxByNameArgs.h"
#include "Types/Manager/LoadSandboxError.h"
#include "Types/Manager/SandboxCreationResult.h"
#include "Utils/SandboxDirectoryUtils.h"

namespace UE::FileSandboxCore
{
FLoadSandboxResult ISandboxManager::LoadNamedSandbox(const FLoadSandboxByNameArgs& InArgs)
{
	TOptional<FString> FullPath = FindSandboxByName(InArgs.Name, InArgs.BaseDirectory);
	if (!FullPath)
	{
		return { MakeError<FLoadSandboxError>(FLoadSandboxError{ ELoadSandboxLoadErrorReason::InvalidName }) };
	}
	
	FLoadSandboxByDirectoryArgs LoadByDirArgs(MoveTemp(*FullPath));
	LoadByDirArgs.InitArgs = InArgs.InitArgs;
	return LoadSandbox(LoadByDirArgs);
}

FDeleteSandboxResult ISandboxManager::DeleteNamedSandbox(const FDeleteSandboxByNameArgs& InArgs)
{
	TOptional<FString> FullPath = FindSandboxByName(InArgs.Name, InArgs.BaseDirectory);
	if (!FullPath)
	{
		return FDeleteSandboxResult(EDeleteSandboxErrorCode::InvalidName);
	}
	
	return DeleteSandbox(MoveTemp(*FullPath));
}

bool ISandboxManager::CanLeaveSandbox() const
{
	if (!HasActiveSandbox())
	{
		return true;
	}
	
	ISandboxLock* ActiveLock = GetActiveLock();
	return !ActiveLock || ActiveLock->CanLeaveSandbox();
}

void ISandboxManager::EnumerateFileChangesByName(
	const FString& InSandboxName, TFunctionRef<FProcessFileChangeSignature> InProcess, const FString& InBaseDirectory
	) const
{
	if (const TOptional<FString> FullPath = FindSandboxByName(InSandboxName, InBaseDirectory))
	{
		EnumerateFileChanges(*FullPath, InProcess);
	}
}
}
