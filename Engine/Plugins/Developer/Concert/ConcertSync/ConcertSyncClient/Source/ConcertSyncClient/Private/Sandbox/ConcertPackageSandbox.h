// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IConcertSandbox.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

namespace UE::FileSandboxCore { class ISandboxInstance; }

namespace UE::ConcertClient
{
/** Handles sandboxing changes made to files while in a Concert session. */
class FConcertPackageSandbox : public FNoncopyable, public IConcertSandbox
{
public:
	
	/** Creates a file sandbox. */
	static TUniquePtr<FConcertPackageSandbox> CreateOrLoad(const FString& InWorkspaceDirectory);
	
	FConcertPackageSandbox();
	virtual ~FConcertPackageSandbox() override;

	//~ Begin IConcertSandbox Interface
	virtual FPersistResult PersistSandbox(TArrayView<const FString> InFiles, FPersistParameters InParams) override;
	virtual void DiscardSandbox(TArray<FName>& PackagesPendingHotReload, TArray<FName>& PackagesPendingPurge) override;
	virtual bool DeletedPackageExistsInNonSandbox(FString InFilename) const override;
	//~ Begin IConcertSandbox Interface

private:
	
	/** Handles some external sandbox shutting down our sandbox (somebody evil can just call ISandboxManager::LeaveSandbox while we're in Concert). */
	void HandleExternalSandboxShutdown(FileSandboxCore::ISandboxInstance& SandboxInstance);
};
}