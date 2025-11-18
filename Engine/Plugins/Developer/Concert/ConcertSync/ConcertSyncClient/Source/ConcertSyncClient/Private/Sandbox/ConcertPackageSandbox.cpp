// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConcertPackageSandbox.h"

#include "ConcertClientPersistData.h"
#include "ConcertLogGlobal.h"
#include "IFileSandboxCoreModule.h"
#include "ISandboxInstance.h"
#include "ISandboxManager.h"
#include "Misc/PackageName.h"
#include "Types/Manager/NewSandboxArgs.h"
#include "Types/Sandbox/DiscardResult.h"

namespace UE::ConcertClient
{
TUniquePtr<FConcertPackageSandbox> FConcertPackageSandbox::Make(const FString& InWorkspaceDirectory)
{
	using namespace FileSandboxCore;
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();

	// TODO DP: We should ask the user nicely whether they are sure to leave the currently active sandbox
	if (SandboxManager.HasActiveSandbox())
	{
		SandboxManager.LeaveSandbox();
	}

	FNewSandboxArgs Args(TEXT("Sandbox"));
	Args.SandboxBasePath = InWorkspaceDirectory;
	const FNewSandboxResult Result = SandboxManager.CreateNewSandbox(Args);
	if (Result.HasError())
	{
		UE_LOG(LogConcert, Error, TEXT("Failed to enter sandbox. Reason: %s"), *LexToString(Result.GetError().Reason));
		return nullptr;
	}
	return MakeUnique<FConcertPackageSandbox>();
}
	
FConcertPackageSandbox::FConcertPackageSandbox()
{
	using namespace FileSandboxCore;
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();
	check(SandboxManager.HasActiveSandbox()); // FConcertPackageSandbox::Make called constructor without any valid sandbox.

	// Listen for external sandbox shutdown. It's not supposed to happen so we warn if it does.
	SandboxManager.OnPreSandboxShutdown().AddRaw(this, &FConcertPackageSandbox::HandleExternalSandboxShutdown);
}

FConcertPackageSandbox::~FConcertPackageSandbox()
{
	using namespace FileSandboxCore;
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();
	SandboxManager.OnPreSandboxShutdown().RemoveAll(this);

	// Must shutdown after we've stopped listening for shutdown to prevent us logging an error incorrectly.
	SandboxManager.LeaveSandbox();
}

FPersistResult FConcertPackageSandbox::PersistSandbox(TArrayView<const FString> InFiles, FPersistParameters InParams)
{
	using namespace FileSandboxCore;
	
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();
	if (ISandboxInstance* Sandbox = SandboxManager.GetActiveSandboxInstance())
	{
		const FPersistArgs Args { InFiles, InParams.bShouldMakeWritableIfNoSourceControl };
		const FPersistResult Result = Sandbox->PersistSandbox(Args);
		return ::FPersistResult(Result.FailureReasons, static_cast<::EPersistStatus>(Result.PersistStatus));
	}

	return ::FPersistResult { .PersistStatus = ::EPersistStatus::Failure };
}
	
void FConcertPackageSandbox::DiscardSandbox(TArray<FName>& PackagesPendingHotReload, TArray<FName>& PackagesPendingPurge)
{
	using namespace FileSandboxCore;
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();
	if (ISandboxInstance* Sandbox = SandboxManager.GetActiveSandboxInstance())
	{
		const FDiscardResult DiscardResult = Sandbox->DiscardSandbox();
		PackagesPendingHotReload.Append(DiscardResult.PackagesPendingHotReload);
		PackagesPendingPurge.Append(DiscardResult.PackagesPendingPurge);
	}
}

bool FConcertPackageSandbox::DeletedPackageExistsInNonSandbox(FString InFilename) const
{
	using namespace FileSandboxCore;
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();
	ISandboxInstance* Sandbox = SandboxManager.GetActiveSandboxInstance();
	return Sandbox && Sandbox->DeletedPackageExistsInNonSandbox(InFilename);
}

void FConcertPackageSandbox::HandleExternalSandboxShutdown(FileSandboxCore::ISandboxInstance& SandboxInstance)
{
	// TODO DP: Maybe investigate API to prevent external code from shutting down our sandbox, e.g. by passing in a TAttribute<bool> with FNewSandboxResult.
	ensureMsgf(false, TEXT("Concert sandbox was shutdown externally"));
	UE_LOG(LogConcert, Error, TEXT("Concert sandbox was shutdown externally"));
}
}

