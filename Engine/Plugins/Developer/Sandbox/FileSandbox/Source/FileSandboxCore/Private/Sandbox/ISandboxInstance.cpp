// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISandboxInstance.h"

#include "Misc/DateTime.h"
#include "Types/EBreakBehavior.h"
#include "Types/Sandbox/DiscardArgs.h"
#include "Types/Sandbox/DiscardResult.h"
#include "Types/Sandbox/PersistArgs.h"
#include "Utils/PackageSandboxUtils.h"

namespace UE::FileSandboxCore
{
void ISandboxInstance::PersistAll()
{
	const FGatheredFileChanges FileChanges = GatherChangedFiles(EFileChangeGatherFlags::None);
	const TArray<FString>& ChangedFiles = FileChanges.NonSandboxPaths;
	PersistSandbox(FPersistArgs{ ChangedFiles });
}

void ISandboxInstance::DiscardAll()
{
	const FDiscardResult Result = DiscardSandbox(FDiscardArgs());
	HotReloadPackages(Result.PackagesPendingHotReload);
	PurgePackages(Result.PackagesPendingPurge);
}

FGatheredFileChanges ISandboxInstance::GatherChangedFiles(EFileChangeGatherFlags InFlags) const
{
	FGatheredFileChanges Result;
	EnumerateFileChanges([this, InFlags, &Result](const FString& InFile, ESandboxFileChange InChange)
	{
		Result.NonSandboxPaths.Add(InFile);
		if (EnumHasAnyFlags(InFlags, EFileChangeGatherFlags::IncludeChangeTypes))
		{
			Result.FileActions.Add(InChange);
		}
		if (EnumHasAnyFlags(InFlags, EFileChangeGatherFlags::IncludeTimestamps))
		{
			const TOptional<FDateTime> Timestamp = GetSandboxedFileTimestamp(InFile);
			Result.Timestamps.Add(Timestamp.Get(FDateTime::MinValue()));
		}
		return EBreakBehavior::Continue;
	});
	return Result;
}

bool ISandboxInstance::HasFileChanges() const
{
	bool bHasChanges = false;
	EnumerateFileChanges([&bHasChanges](const FString& InFile, ESandboxFileChange InChange)
	{
		bHasChanges = true;
		return EBreakBehavior::Break;
	});
	return bHasChanges;
}
}
