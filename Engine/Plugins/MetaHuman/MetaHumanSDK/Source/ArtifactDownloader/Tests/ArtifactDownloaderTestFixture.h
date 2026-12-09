// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Misc/Optional.h"
#include "Misc/OutputDevice.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"

#include "ArtifactDownloaderCommon.h"
#include "ArtifactDownloaderLimits.h"
#include "ArtifactDownloaderTypes.h"
#include "ArtifactMockServer.h"
#include "ArtifactService.h"

class FAutomationTestBase;
class IFileHandle;

// Shared by the ADM tests: latent steps, the mock, the log capture and temp folders.

namespace UE::ArtifactDownloader::Tests
{
/** Longest wait for one step that names no other limit. */
inline constexpr double StepTimeoutSeconds = 15.0;

/** Bearer token of the runs. Must never reach the log or an error. */
inline const TCHAR* const SecretToken = TEXT("adm-secret-token-7f3a91");

/** Configs in the tests use single quotes. */
FString Json(const FString& SingleQuoted);

/** Always gives Token. An empty one is signed out. */
FArtifactTokenGetter FixedToken(const FString& Token);

/** True when the text holds the token, a bearer header or a signed link. */
bool HasSecret(const FString& Text);

/** Adds a test error unless Actual is Expected. */
bool CheckOutcome(FAutomationTestBase& Test, const FString& What, const EArtifactOutcome Actual, const EArtifactOutcome Expected);

/** Unset is Ok. Checks the status too when an error is expected, and that no secret is in it. */
bool CheckError(
    FAutomationTestBase& Test, const FString& What, const TOptional<FArtifactError>& Error, const EArtifactOutcome Expected, const int32 HttpStatus = 0
);

/** A value is Ok. */
template<typename ValueType>
bool CheckResult(FAutomationTestBase& Test, const FString& What, const TValueOrError<ValueType, FArtifactError>& Result, const EArtifactOutcome Expected)
{
	const FArtifactError* Error = Result.TryGetError();
	const FString Seen = Error != nullptr ? FString::Printf(TEXT("%s (%s)"), *What, *Error->Detail) : What;
	return CheckOutcome(Test, Seen, Error != nullptr ? Error->Code : EArtifactOutcome::Ok, Expected);
}

/** True where an open file blocks a rename or delete. Adds a note when it does not. */
bool CanHoldFilesOpen(FAutomationTestBase& Test);

/** A write handle that blocks renaming and deleting the file. The content stays. */
TUniquePtr<IFileHandle> HoldOpen(const FString& Path);

/** Keeps every log line while it lives. Any thread. */
class FLogCapture : public FOutputDevice
{
public:
	FLogCapture();
	virtual ~FLogCapture() override;

	FLogCapture(const FLogCapture&) = delete;
	FLogCapture& operator=(const FLogCapture&) = delete;

	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override;

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	/** Lines of LogArtifactDownloader. */
	TArray<FString> GetModuleLines() const;

	/** Lines of every category. */
	TArray<FString> GetAllLines() const;

private:
	mutable FCriticalSection LinesLock;
	TArray<FString> ModuleLines;
	TArray<FString> OtherLines;
};

/** A fresh folder under the automation temp folder. Deleted with everything in it. */
class FTestFolder
{
public:
	explicit FTestFolder(const TCHAR* TestName);
	~FTestFolder();

	FTestFolder(const FTestFolder&) = delete;
	FTestFolder& operator=(const FTestFolder&) = delete;

	const FString Folder;

	/** Absolute. Not on disk until a test writes it. */
	const FString Target;
};

/** What one latent test shares between its steps. Stops the service and the mock when it goes. */
class FTestRun : public TSharedFromThis<FTestRun>
{
public:
	/** The limits stay in use while the run lives. */
	explicit FTestRun(FAutomationTestBase& InTest, const FArtifactLimits& InLimits = FArtifactLimits());
	virtual ~FTestRun();

	FTestRun(const FTestRun&) = delete;
	FTestRun& operator=(const FTestRun&) = delete;

	/** Starts the mock with the config and makes the service. False with a test error. */
	bool StartMock(const FString& ConfigJson, FArtifactTokenGetter TokenGetter);

	/** Replaces the service. The client adds /api/ue/content/ to the mock's root. */
	void NewService(FArtifactTokenGetter TokenGetter);

	/** Adds a test error and skips the steps still queued. */
	void Fail(const FString& Message);

	/** Queues a step: Start once, IsDone each tick until true or the limit, then OnDone. */
	void Step(const FString& Name, TFunction<void()> Start, TFunction<bool()> IsDone, TFunction<void()> OnDone, const double TimeoutSeconds);

	/** A step with no wait. */
	void Then(const FString& Name, TFunction<void()> Start);

	/** Waits, then runs OnDone. */
	void Pause(const double Seconds, TFunction<void()> OnDone);

	/** Requests since ClearRequests, of one call or of all. Fails the run on a read error. */
	TArray<FArtifactMockRequest> Requests(const TCHAR* Call = nullptr);

	/** Last step: no token or signed link in the log. */
	void Finish();

	FAutomationTestBase& Test;
	FLogCapture LogCapture;
	FScopedArtifactLimits Limits;
	FArtifactMockServer Mock;
	TUniquePtr<FArtifactService> Service;
	bool bAborted = false;

	/** Signed links handed out, looked for in the log. */
	TArray<FString> SeenLinks;
};
} // namespace UE::ArtifactDownloader::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
