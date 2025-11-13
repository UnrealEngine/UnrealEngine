// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxSystemViewModel.h"

#include "Data/SandboxMetaData.h"
#include "Framework/Data/CreateSandboxArgs.h"
#include "Framework/Data/SandboxItem.h"
#include "IFileSandboxCoreModule.h"
#include "ISandboxInstance.h"
#include "ISandboxManager.h"
#include "Misc/Paths.h"
#include "Templates/Function.h"
#include "Types/EBreakBehavior.h"
#include "Types/Manager/LoadSandboxByDirectoryArgs.h"
#include "Types/Manager/NewSandboxArgs.h"

#define LOCTEXT_NAMESPACE "FSandboxSystemViewModel"

namespace UE::SandboxedEditing
{
bool FSandboxSystemViewModel::CreateNewSandbox(const FCreateSandboxArgs& InArgs)
{
	if (!CanCreateNewSandbox(InArgs.Name))
	{
		return false;
	}
	
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxManager& SandboxManager = Module.GetSandboxManager();

	if (SandboxManager.HasActiveSandbox())
	{
		SandboxManager.LeaveSandbox();
	}

	const FNewSandboxArgs Args(InArgs.Name, InArgs.Description);
	return SandboxManager.CreateNewSandbox(Args).HasValue();
}

bool FSandboxSystemViewModel::CanCreateNewSandbox(const FString& InName, FText* Reason)
{
	FileSandboxCore::EDirectorySuitability Suitability = FileSandboxCore::DetermineDirectorySuitability(InName);

	if (Reason)
	{
		*Reason = FileSandboxCore::FormatDirectorySuitabilityAsReason(Suitability, InName);
	}
	
	return Suitability == FileSandboxCore::EDirectorySuitability::Suitable;
}

bool FSandboxSystemViewModel::LoadSandbox(const FString& InRootDirectory)
{
	if (CanLoadSandbox(InRootDirectory))
	{
		using namespace FileSandboxCore;
		IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
		ISandboxManager& SandboxManager = Module.GetSandboxManager();
		return SandboxManager.LoadSandbox(FLoadSandboxByDirectoryArgs{ InRootDirectory }).HasValue();
	}
	return false;
}

bool FSandboxSystemViewModel::CanLoadSandbox(const FString& InRootDirectory)
{
	return !IsActiveSandbox(InRootDirectory);
}

bool FSandboxSystemViewModel::IsActiveSandbox(const FString& InRootDirectory) const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxManager& SandboxManager = Module.GetSandboxManager();
	ISandboxInstance* Instance = SandboxManager.GetActiveSandboxInstance();
	return Instance && FPaths::IsSamePath(Instance->GetRootDirectory(), InRootDirectory);
}

void FSandboxSystemViewModel::LeaveSandbox() const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxManager& SandboxManager = Module.GetSandboxManager();
	SandboxManager.LeaveSandbox();
}

bool FSandboxSystemViewModel::CanLeaveSandbox() const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxManager& SandboxManager = Module.GetSandboxManager();
	return SandboxManager.GetActiveSandboxInstance() != nullptr;
}

void FSandboxSystemViewModel::PersistAllChanges() const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxManager& SandboxManager = Module.GetSandboxManager();
	ISandboxInstance* Instance = SandboxManager.GetActiveSandboxInstance();
	
	if (CanPersistAllChanges() && ensure(Instance))
	{
		Instance->PersistAll();
	}
}

bool FSandboxSystemViewModel::CanPersistAllChanges() const
{
	return HasActiveSandbox();
}

void FSandboxSystemViewModel::DiscardAllChanges() const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxManager& SandboxManager = Module.GetSandboxManager();
	ISandboxInstance* Instance = SandboxManager.GetActiveSandboxInstance();
	
	if (CanDiscardAllChanges() && ensure(Instance))
	{
		Instance->DiscardAll();
	}
}

bool FSandboxSystemViewModel::CanDiscardAllChanges() const
{
	return HasActiveSandbox();
}

FString FSandboxSystemViewModel::GetActiveSandboxName() const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	ISandboxInstance* SandboxInstance = Module.GetSandboxManager().GetActiveSandboxInstance();
	return SandboxInstance ? SandboxInstance->GetInitialMetaData().Name : FString();
}

bool FSandboxSystemViewModel::HasActiveSandbox() const
{
	using namespace FileSandboxCore;
	IFileSandboxCoreModule& Module = IFileSandboxCoreModule::Get();
	return Module.GetSandboxManager().GetActiveSandboxInstance() != nullptr;
}

TArray<FSandboxItem> FSandboxSystemViewModel::GetKnownSandboxes() const
{
	using namespace FileSandboxCore;
	
	// This is very inefficient because it loads up every single manifest file, parses the JSON, etc.
	// We should add a cache to FileSandboxCore for this.
	TArray<FSandboxItem> SandboxDirectories;
	ForEachSandbox([&SandboxDirectories](const FString& Directory)
	{
		if (TOptional<FFileSandboxCore_SandboxMetaData> MetaData = LoadMetaData(Directory))
		{
			SandboxDirectories.Emplace(MoveTemp(MetaData->Name), MoveTemp(MetaData->Description), Directory);
		}
		return EBreakBehavior::Continue;
	});

	// Display them in alphabetical order
	SandboxDirectories.Sort();
	
	return SandboxDirectories;
}
}

#undef LOCTEXT_NAMESPACE