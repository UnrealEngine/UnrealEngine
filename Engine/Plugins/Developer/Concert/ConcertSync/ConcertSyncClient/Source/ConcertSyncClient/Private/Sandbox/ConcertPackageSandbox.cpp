// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConcertPackageSandbox.h"

#include "ConcertClientPersistData.h"
#include "ConcertLogGlobal.h"
#include "IFileSandboxCoreModule.h"
#include "ISandboxInstance.h"
#include "ISandboxManager.h"
#include "Misc/PackageName.h"
#include "Types/Manager/LoadSandboxByNameArgs.h"
#include "Types/Manager/NewSandboxArgs.h"
#include "Types/Manager/SandboxCreationResult.h"
#include "Types/Sandbox/DiscardResult.h"

namespace UE::ConcertClient
{
namespace Private
{
static bool CreateNewSandbox(
	FileSandboxCore::ISandboxManager& InSandboxManager, const FileSandboxCore::FSandboxInitArgs& InInitArgs,
	const FString& InSandboxName, const FString& InWorkspaceDirectory
	)
{
	using namespace FileSandboxCore;
	
	FNewSandboxArgs Args(InSandboxName);
	Args.SandboxBasePath = InWorkspaceDirectory;
	Args.InitArgs = InInitArgs;
	
	const FNewSandboxResult Result = InSandboxManager.CreateNewSandbox(Args);
	
	const bool bIsSuccess = Result.HasValue();
	UE_CLOG(!bIsSuccess, LogConcert, Error, TEXT("Failed to create sandbox. Reason: %s"), *LexToString(Result.GetError().Reason));
	return bIsSuccess;
}
	
static bool LoadSandbox(
	FileSandboxCore::ISandboxManager& InSandboxManager, const FileSandboxCore::FSandboxInitArgs& InInitArgs, 
	const FString& InSandboxName, const FString& InWorkspaceDirectory
	)
{
	using namespace FileSandboxCore;
	
	FLoadSandboxByNameArgs Args(InSandboxName, InWorkspaceDirectory);
	Args.InitArgs = InInitArgs;
	
	const FLoadSandboxResult Result = InSandboxManager.LoadNamedSandbox(Args);
	
	const bool bIsSuccess = Result.HasValue();
	UE_CLOG(!bIsSuccess, LogConcert, Error, TEXT("Failed to load sandbox. Reason: %s"), *LexToString(Result.GetError().Reason));
	return bIsSuccess;
}
}
	
TUniquePtr<FConcertPackageSandbox> FConcertPackageSandbox::CreateOrLoad(const FString& InWorkspaceDirectory)
{
	using namespace FileSandboxCore;
	ISandboxManager& SandboxManager = IFileSandboxCoreModule::Get().GetSandboxManager();

	// TODO DP: We should ask the user nicely whether they are sure to leave the currently active sandbox
	if (SandboxManager.HasActiveSandbox())
	{
		SandboxManager.LeaveSandbox();
	}

	const FString SandboxName(TEXT("Sandbox"));
	const TOptional<FString> ExistingDirectory = FindSandboxByName(SandboxName, InWorkspaceDirectory);
	
	// This causes ISourceControlState::IsLocal to return false.
	// Concert live propagates assets to other clients, so no assets can be local
	// This is used to determine whether redirector assets are left when things are renamed
	const FSandboxInitArgs InitArgs { .Flags = ESandboxInitFlags::ForceRedirectorsOnRenameInSourceControl };
	
	if (ExistingDirectory && Private::LoadSandbox(SandboxManager, InitArgs, SandboxName, InWorkspaceDirectory))
	{
		return MakeUnique<FConcertPackageSandbox>();
	}
	
	if (Private::CreateNewSandbox(SandboxManager, InitArgs, SandboxName, InWorkspaceDirectory))
	{
		return MakeUnique<FConcertPackageSandbox>();
	}
	
	return nullptr;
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