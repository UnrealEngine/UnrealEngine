// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxManager.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "LogFileSandbox.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Types/Manager/DeleteSandboxByDirectoryArgs.h"
#include "Types/Manager/DeleteSandboxResult.h"
#include "Types/Manager/LoadSandboxByDirectoryArgs.h"
#include "Types/Manager/LoadSandboxError.h"
#include "Types/Manager/NewSandboxArgs.h"
#include "Types/Manager/NewSandboxError.h"
#include "Types/Manager/SandboxCreationResult.h"
#include "Utils/FileSandboxUtils.h"

namespace UE::FileSandboxCore
{
FSandboxManager::FSandboxManager()
{
	FCoreDelegates::OnEnginePreExit.AddRaw(this, &FSandboxManager::OnEngineExit);
}

FSandboxManager::~FSandboxManager()
{
	FCoreDelegates::OnEnginePreExit.RemoveAll(this);
}

FNewSandboxResult FSandboxManager::CreateNewSandbox(const FNewSandboxArgs& InArgs)
{
	const FString AbsoluteRoot = FPaths::ConvertRelativePathToFull(InArgs.SandboxBasePath);
	
	const FString& Name = InArgs.MetaData.Name;
	if (DetermineDirectorySuitability(Name, InArgs.SandboxBasePath) != EDirectorySuitability::Suitable)
	{
		return { MakeError(FNewSandboxError{ ENewSandboxErrorReason::UnsuitablePath }) };
	}

	LeaveSandbox();
	
	const FString NewDirectory = FPaths::Combine(InArgs.SandboxBasePath, Name);
	ActiveSandbox = FSandboxInstance::CreateNewSandbox(NewDirectory, InArgs.InitArgs, InArgs.MetaData);
	ISandboxInstance* Instance = ActiveSandbox.Get();
	if (!Instance)
	{
		return { MakeError(FNewSandboxError{ ENewSandboxErrorReason::IOError }) };
	}
	
	OnPostSandboxStartupDelegate.Broadcast(*Instance);
	return { MakeValue(Instance) };
}

FLoadSandboxResult FSandboxManager::LoadSandbox(const FLoadSandboxByDirectoryArgs& InLoadArgs)
{
	const FString AbsoluteRoot = FPaths::ConvertRelativePathToFull(InLoadArgs.SandboxRootPath);
	if (!IsRootSandboxDirectory(AbsoluteRoot))
	{
		UE_LOG(LogFileSandbox, Error, TEXT("Directory %s does not contain any sandbox"), *AbsoluteRoot);
		return { MakeError(FLoadSandboxError{ ELoadSandboxLoadErrorReason::InvalidDirectory }) };
	}

	// This could happen if the sandbox is placed in the root e.g. "D:/".
	// It means that the sandbox was not created in GetBaseSandboxDirectory. 
	// Names are just a simplified concept for managing sandboxes that are placed in this default folder.
	// This is a custom sandbox so it's beyond the default workflow.
	const FString LastDirectoryName = FPaths::GetPathLeaf(AbsoluteRoot);
	UE_CLOG(LastDirectoryName.IsEmpty(), LogFileSandbox, Warning, TEXT("Sandbox placed %s will not have any name."), *AbsoluteRoot);
	const TOptional<FString> SandboxName = LastDirectoryName.IsEmpty() ? LastDirectoryName : TOptional<FString>{};

	LeaveSandbox();
	
	ActiveSandbox = FSandboxInstance::LoadSandbox(AbsoluteRoot, InLoadArgs.InitArgs);
	ISandboxInstance* Instance = ActiveSandbox.Get();
	if (!Instance)
	{
		return { MakeError(FLoadSandboxError{ ELoadSandboxLoadErrorReason::IOError }) };
	}
	
	OnPostSandboxStartupDelegate.Broadcast(*Instance);
	return { MakeValue(Instance) };
}

FDeleteSandboxResult FSandboxManager::DeleteSandbox(const FDeleteSandboxByDirectoryArgs& InArgs)
{
	if (!IsRootSandboxDirectory(InArgs.Directory))
	{
		return EDeleteSandboxErrorCode::InvalidDirectory;
	}
	
	if (ActiveSandbox && FPaths::IsSamePath(ActiveSandbox->GetRootDirectory(), InArgs.Directory))
	{
		LeaveSandbox();
	}

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	return PlatformFile.DeleteDirectoryRecursively(*InArgs.Directory)
		? EDeleteSandboxErrorCode::Success
		: EDeleteSandboxErrorCode::IOError;
}

void FSandboxManager::LeaveSandbox(const FLeaveSandboxArgs& InLeaveArgs)
{
	if (ISandboxInstance* Instance = ActiveSandbox.Get())
	{
		OnPreSandboxShutdownDelegate.Broadcast(*Instance);
		ActiveSandbox.Reset();
		OnPostSandboxShutdownDelegate.Broadcast();
	}
}

void FSandboxManager::OnEngineExit()
{
	LeaveSandbox();
}
}
