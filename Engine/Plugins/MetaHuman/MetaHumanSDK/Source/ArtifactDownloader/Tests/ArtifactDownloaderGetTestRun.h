// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "IEditorAccount.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

#include "ArtifactDownloaderEngine.h"
#include "ArtifactDownloaderSubsystem.h"
#include "ArtifactDownloaderTestFixture.h"
#include "ArtifactDownloaderTypes.h"
#include "ArtifactLocalStore.h"
#include "ArtifactService.h"

// Shared by the job and subsystem tests: a subsystem on the mock, a fake host account,
// and what each Get and Query gave back.

namespace UE::ArtifactDownloader::Tests
{
/** Three versions, no agreement. The file most tests get is 1.0.0. */
inline const TCHAR* const ItemA = TEXT("mh-models");

/** One version, 2.0.0. */
inline const TCHAR* const ItemB = TEXT("mh-other");

/** The versions of ItemA, and the agreement 'eula'. */
inline const TCHAR* const ItemLicensed = TEXT("mh-licensed");

/** One version, 1.0.0, and the agreements 'eula' and 'terms'. */
inline const TCHAR* const ItemTwoAgreements = TEXT("mh-two");

/** One version, 0.1.0, not live. */
inline const TCHAR* const ItemNotLive = TEXT("mh-draft");

inline const TCHAR* const TestPluginName = TEXT("MetaHumanSDK");

/** Bytes of 1.0.0 and of the smaller items' one file. Not a multiple of the mock's chunk. */
inline constexpr int64 FileSize = 300000;

/** Bytes of 1.2.1, the live version. */
inline constexpr int64 LiveSize = 320000;

/** Bytes of 1.1.0. */
inline constexpr int64 SmallSize = 200000;

/** Version 2 of 'eula' and version 1 of 'terms', as the mock has them. */
inline constexpr int32 EulaVersion = 2;
inline constexpr int32 TermsVersion = 1;
inline const TCHAR* const EulaText = TEXT("Eula text, version 2.");
inline const TCHAR* const TermsText = TEXT("Terms text.");

/** Message of NotSignedIn when the host is signed out, or there is no host. */
inline const TCHAR* const SignInMessage = TEXT("Sign in to download this content.");

/** Message of NotSignedIn when the host says signed in, but the token is missing or refused. */
inline const TCHAR* const SignInExpiredMessage = TEXT("Your sign-in may have expired. Try again, or sign out and sign in again.");

/** Short waits and few attempts, so a test that retries takes seconds. */
FArtifactLimits QuickLimits(const int32 ServiceCallRetries = 0);

/**
 * The items above. Faults are fault rules, Accepted is what the service holds, such as 'eula':2.
 * RangePick is the version the mock answers for ^1.0.0 on ItemA. ^9.0.0 fits nothing.
 */
FString MockConfig(const FString& Faults = FString(), const FString& Accepted = FString(), const TCHAR* RangePick = TEXT("1.2.1"));

/** True when a wait is the page's value cut by the jitter: page x [0.8, 1.0]. */
bool IsJitteredWait(const float Seen, const float PageSeconds);

/** The host's account, as a test sets it. */
class FFakeEditorAccount : public IEditorAccount
{
public:
	virtual bool IsSignedIn() const override
	{
		return bSignedIn;
	}

	virtual bool CanSignIn() const override
	{
		return bCanSignIn;
	}

	virtual bool StartSignIn() override
	{
		++StartSignInCalls;
		if (!bCanSignIn)
		{
			return false;
		}

		// As the real host: it is signing in now, and says so before this returns.
		bCanSignIn = false;
		Changed.Broadcast();
		return true;
	}

	virtual FSimpleMulticastDelegate& OnAccountChanged() override
	{
		return Changed;
	}

	/** Changes the sign-in and tells the watchers. */
	void SetSignedIn(const bool bNow)
	{
		bSignedIn = bNow;
		Changed.Broadcast();
	}

	bool bSignedIn = true;
	bool bCanSignIn = false;
	int32 StartSignInCalls = 0;
	FSimpleMulticastDelegate Changed;
};

/** The host a run starts with. */
enum class EGetTestHost : uint8
{
	SignedIn,
	SignedOut,
	/** No account at all. */
	None
};

/** What one Get gave back. */
struct FGetCall
{
	FString Name;
	TSharedPtr<FArtifactRequestHandle> Handle;

	/** Every progress call, and the clock at each. */
	TArray<FArtifactProgress> Progress;
	TArray<double> ProgressTimes;

	TOptional<FArtifactOutcome> Outcome;

	/** OnComplete calls seen. More than one is a bug. */
	int32 Completes = 0;

	/** Clock at GetItem and at OnComplete. */
	double StartedAt = 0.0;
	double CompletedAt = 0.0;

	/** Runs inside each progress call, after it is kept. For a Cancel inside the callback. */
	TFunction<void(FGetCall&, const FArtifactProgress&)> OnProgressHook;

	bool IsDone() const
	{
		return Completes > 0;
	}

	/** Progress calls and OnComplete calls so far. */
	int32 Callbacks() const
	{
		return Progress.Num() + Completes;
	}

	bool SawState(const EArtifactDownloaderState State) const;

	/** True when the last progress call had State. */
	bool IsIn(const EArtifactDownloaderState State) const;

	/** BytesDone of the last progress call. */
	int64 BytesDone() const;

	/** Highest Attempt seen. */
	int32 MaxAttempt() const;

	/** Index of the first progress call with State, or INDEX_NONE. */
	int32 FirstIndexOf(const EArtifactDownloaderState State) const;

	/** The states in the order seen, repeats dropped: "FetchingLink Downloading Done". */
	FString StateOrder() const;

	/** The outcome's code, or InternalError when OnComplete has not fired. */
	EArtifactOutcome Code() const;
};

/** What one Query gave back. */
struct FQueryCall
{
	FString Name;
	TSharedPtr<FArtifactRequestHandle> Handle;
	TOptional<FArtifactQueryResult> Result;
	int32 Completes = 0;
	double StartedAt = 0.0;
	double CompletedAt = 0.0;

	bool IsDone() const
	{
		return Completes > 0;
	}
};

/** The target and what its record says. Two of them compare equal when nothing changed. */
struct FDiskState
{
	bool bTarget = false;
	TArray<uint8> Target;
	bool bRecord = false;
	FString RecordItem;
	FString RecordVersion;
	FString RecordSha256;
	int64 RecordSize = 0;

	bool operator==(const FDiskState& Other) const;
};

/** A run with a subsystem of its own on the mock. Its destructor shuts the subsystem down first. */
class FGetTestRun : public FTestRun
{
public:
	FGetTestRun(FAutomationTestBase& InTest, const TCHAR* FolderName, const FArtifactLimits& InLimits = QuickLimits());
	virtual ~FGetTestRun() override;

	/** Starts the mock and makes the subsystem. An empty Token is no token. With no host the Gets are anonymous. */
	bool Start(const FString& ConfigJson, const EGetTestHost Host = EGetTestHost::SignedIn, const FString& Token = SecretToken);

	/** Deinitialize, as the editor does at close. Safe twice. */
	void Shutdown();

	// Steps. Each one is queued and runs after the ones before it.

	/** A new config for the mock. Forgets the requests seen so far. */
	void SetConfig(const FString& ConfigJson);

	/** Forgets the requests seen so far. */
	void ClearRequests();

	/** Stops the mock: the service cannot be reached. */
	void StopMock();

	/** Waits for Condition, then runs Do. */
	void When(const FString& Name, TFunction<bool()> Condition, TFunction<void()> Do = nullptr, const double TimeoutSeconds = StepTimeoutSeconds);

	/** One Get to its end, which must be Expected. Then Check runs. */
	TSharedRef<FGetCall> Get(
	    const FString& Name,
	    const FArtifactGetRequest& Request,
	    const EArtifactOutcome Expected,
	    TFunction<void(const FGetCall&)> Check = nullptr,
	    const double TimeoutSeconds = StepTimeoutSeconds
	);

	/** Starts a Get and goes on at once. */
	TSharedRef<FGetCall> StartGet(const FString& Name, const FArtifactGetRequest& Request);

	/** Waits for a started Get to end. */
	void Await(
	    const TSharedRef<FGetCall>& Call,
	    const EArtifactOutcome Expected,
	    TFunction<void(const FGetCall&)> Check = nullptr,
	    const double TimeoutSeconds = StepTimeoutSeconds
	);

	/** One Query to its end, then Check. */
	TSharedRef<FQueryCall> Query(
	    const FString& Name,
	    const FString& ItemId,
	    const FString& TargetPath,
	    const EArtifactOutcome Expected,
	    TFunction<void(const FArtifactQueryResult&)> Check = nullptr,
	    const double TimeoutSeconds = StepTimeoutSeconds
	);

	/** Reads the file's size and hash from item info. Forgets the requests after. */
	void LearnFile(const FString& ItemId, const FString& Version);

	/** Makes the part of a learned file Bytes of filler, not the file's bytes. 0 deletes it. */
	void WritePart(const FString& ItemId, const FString& Version, const int64 Bytes, const FString& TargetPath = FString());

	/** Hashes the target against item info. The mock must run. */
	void CheckTargetHash(const FString& Name, const FString& ItemId, const FString& Version, const FString& TargetPath = FString());

	/** After a pause: the call got no callback since Callbacks was read, and its handle is done. */
	void CheckNoCallbackSince(const TSharedRef<FGetCall>& Call, const TSharedRef<int32>& Callbacks, const double PauseSeconds = 1.0);

	// Not steps. These act at once, inside a step.

	/** A request for the run's target, or for TargetPath. The callbacks are bound when it starts. */
	[[nodiscard]] FArtifactGetRequest MakeGet(const FString& ItemId, const FString& Version, const FString& TargetPath = FString()) const;

	/** GetItem with the callbacks bound to Call. False with a failed run when it is refused. */
	bool BeginGet(const TSharedRef<FGetCall>& Call, const FArtifactGetRequest& Request);

	/** QueryItem with the callback bound to Call. */
	bool BeginQuery(const TSharedRef<FQueryCall>& Call, const FString& ItemId, const FString& TargetPath);

	/** Statuses of the requests the mock saw, of one call or of all: "500 503 200". Empty for none. */
	FString RequestStatuses(const TCHAR* Call = nullptr);

	/** Checks RequestStatuses against Expected. */
	void ExpectRequests(const FString& Name, const TCHAR* Call, const FString& Expected);

	/** Checks that every service request the mock saw had a bearer token, or that none had. At least one must be there. */
	void ExpectToken(const FString& Name, const bool bExpected);

	/** Path of a learned file's part. Empty with a failed run when the file was not learned. */
	FString PartPath(const FString& ItemId, const FString& Version, const FString& TargetPath = FString());

	/** Size of a learned file's part, or -1 when there is none. */
	int64 PartSize(const FString& ItemId, const FString& Version, const FString& TargetPath = FString());

	/** True when a part file of any hash is next to the target, an empty one too. */
	bool HasAnyPart(const FString& TargetPath = FString()) const;

	/** The record names the item, version and size, and the target has that size. */
	void CheckRecord(const FString& Name, const FString& ItemId, const FString& Version, const int64 Size, const FString& TargetPath = FString());

	/** What GetLocalVersion says. Unset for nothing on disk. */
	TOptional<FString> LocalVersion(const FString& ItemId, const FString& TargetPath = FString());

	FDiskState ReadDisk(const FString& TargetPath = FString()) const;

	/** Files under the run's folder, at any depth. */
	int32 CountFiles() const;

	/** Deleted with the run. */
	FTestFolder Folder;

	/** The fake hosts. They outlive the subsystem. */
	FFakeEditorAccount Account;
	FFakeEditorAccount SecondAccount;

	/** The host the subsystem finds when a request starts. Null is no host. A test may change it. */
	IEditorAccount* HostAccount = nullptr;

	/** The service URL the subsystem reads when a request starts. Empty is no URL. A test may change it. */
	FString ServiceUrl;

	TStrongObjectPtr<UArtifactDownloaderSubsystem> Subsystem;

	/** Times the subsystem asked for the token. */
	int32 TokenReads = 0;

	/** Every outcome code a Get of this run ended with. */
	TSet<EArtifactOutcome> OutcomesSeen;

private:
	/** The run's target for an empty path. */
	const FString& TargetOr(const FString& TargetPath) const;

	/** Message and Detail of an outcome must hold no secret. */
	void CheckNoSecret(const FString& Name, const FText& Message, const FString& Detail);

	/** Learned files, by item and version. */
	TMap<FString, FArtifactFileInfo> Files;

	FArtifactVerifyHandle VerifyHandle;
	bool bShutDown = false;
};
} // namespace UE::ArtifactDownloader::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
