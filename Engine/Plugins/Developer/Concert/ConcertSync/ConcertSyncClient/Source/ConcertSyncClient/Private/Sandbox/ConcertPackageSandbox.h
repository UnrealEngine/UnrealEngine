// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IConcertSandbox.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

class FConcertSyncClientLiveSession;

namespace UE::FileSandboxCore { class ISandboxInstance; }

namespace UE::ConcertSyncClient
{
class FConcertSandboxLock;

/** Handles sandboxing changes made to files while in a Concert session. */
class FConcertPackageSandbox : public FNoncopyable, public IConcertSandbox
{
public:
	
	/** Creates a file sandbox. */
	static TUniquePtr<FConcertPackageSandbox> CreateOrLoad(
		const TSharedRef<FConcertSyncClientLiveSession>& InLiveSession, const FString& InClientRole
		);
	
	explicit FConcertPackageSandbox(const TSharedRef<FConcertSandboxLock> InLock);
	virtual ~FConcertPackageSandbox() override;

	//~ Begin IConcertSandbox Interface
	virtual FPersistResult PersistSandbox(TArrayView<const FString> InFiles, FPersistParameters InParams) override;
	virtual void DiscardSandbox(TArray<FName>& PackagesPendingHotReload, TArray<FName>& PackagesPendingPurge) override;
	virtual bool DeletedPackageExistsInNonSandbox(FString InFilename) const override;
	//~ Begin IConcertSandbox Interface
	
private:
	
	/** Interacts with the sandbox system to prevent sandbox from being left while in Concert session. */
	const TSharedRef<FConcertSandboxLock> Lock;
};
}