// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISandboxManager.h"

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
}
