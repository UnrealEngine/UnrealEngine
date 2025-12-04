// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISandboxInstance.h"

#include "Types/Sandbox/DiscardArgs.h"
#include "Types/Sandbox/DiscardResult.h"
#include "Types/Sandbox/PersistArgs.h"
#include "Utils/PackageSandboxUtils.h"

namespace UE::FileSandboxCore
{
void ISandboxInstance::PersistAll()
{
	const TArray<FString> ChangedFiles = GatherChangedFiles();
	PersistSandbox(FPersistArgs{ ChangedFiles });
}

void ISandboxInstance::DiscardAll()
{
	const FDiscardResult Result = DiscardSandbox(FDiscardArgs());
	HotReloadPackages(Result.PackagesPendingHotReload);
	PurgePackages(Result.PackagesPendingPurge);
}
}
