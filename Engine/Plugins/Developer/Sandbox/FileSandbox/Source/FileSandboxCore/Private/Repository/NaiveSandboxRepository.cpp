// Copyright Epic Games, Inc. All Rights Reserved.

#include "NaiveSandboxRepository.h"

#include "ISandboxManager.h"
#include "Types/EBreakBehavior.h"
#include "Types/RepositoryChangedEvent.h"
#include "Utils/SandboxDirectoryUtils.h"

namespace UE::FileSandboxCore
{
FNaiveSandboxRepository::FNaiveSandboxRepository(FString InBaseDirectory, ISandboxManager& InManager)
	: BaseDirectory(MoveTemp(InBaseDirectory))
	, Manager(InManager)
{
	Manager.OnPostSandboxStartup().AddRaw(this, &FNaiveSandboxRepository::OnSandboxStartup);
}

FNaiveSandboxRepository::~FNaiveSandboxRepository()
{
	Manager.OnPostSandboxStartup().RemoveAll(this);
}

void FNaiveSandboxRepository::ForEachSandbox(TFunctionRef<EBreakBehavior(const FString& InRootPath, const FFileSandboxCore_SandboxMetaData&)> InProcessSandboxes)
{
	FileSandboxCore::ForEachSandbox([this, &InProcessSandboxes](const FString& InRootPath)
	{
		EBreakBehavior Behavior = EBreakBehavior::Continue;
		ReadMetaData(InRootPath, [&InRootPath, &InProcessSandboxes, &Behavior](const FFileSandboxCore_SandboxMetaData& InMetaData)
		{
			Behavior = InProcessSandboxes(InRootPath, InMetaData);
		});
		return Behavior;
	}
	, BaseDirectory);
}

int32 FNaiveSandboxRepository::NumSandboxes() const
{
	int32 Num = 0;
	FileSandboxCore::ForEachSandbox([&Num](auto){ ++Num; return EBreakBehavior::Continue; }, BaseDirectory);
	return Num;
}

bool FNaiveSandboxRepository::ReadMetaData(const FString& InRootPath, TFunctionRef<void(const FFileSandboxCore_SandboxMetaData&)> InProcessMetadata)
{
	if (const TOptional<FFileSandboxCore_SandboxMetaData> MetaData = FileSandboxCore::LoadMetaData(InRootPath))
	{
		InProcessMetadata(*MetaData);
		return true;
	}
	return false;
}

void FNaiveSandboxRepository::OnSandboxStartup(ISandboxInstance& SandboxInstance) const
{
	const FString RootDir(SandboxInstance.GetRootDirectory());
	OnSandboxesChangedDelegate.Broadcast(FRepositoryChangedEvent{ .AddedSandboxPaths = MakeArrayView(&RootDir, 1) });
}
}
