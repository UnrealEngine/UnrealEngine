// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneLogCapture.h"
#include "PlayCheckSceneRecordingTests.h"

#include "PlayCheckSceneLogTests.generated.h"

/**
 * The shared log capture on its own, and what recordings and the log tally make of it. Lines are handed to the
 * capture's Serialize directly, as the log redirector would, so they reach no other output device and no test sees
 * them as warnings; script exceptions go through CaptureScriptException, since a test cannot build the FFrame the
 * engine's delegate passes.
 */
UCLASS(Abstract)
class UPlayCheckSceneLogTestBase : public UPlayCheckSceneRecordingTestBase
{
	GENERATED_BODY()

public:
	virtual FString GetTags_Implementation() const override;
	virtual void Teardown_Implementation(UModularTestSuite* Suite) override;

protected:
	/** Subscribes, unsubscribed again at teardown. */
	TSharedRef<UE::PlayCheckScene::FLogSubscription> Subscribe(int32 PIEInstance, ELogVerbosity::Type MostVerbose, const FString& CategoryPattern = FString());

	/** Logs Message as the redirector would hand it to the capture, on this thread. */
	static void Log(const TCHAR* Message, ELogVerbosity::Type Verbosity, FName Category = TEXT("LogTemp"));

	/** The drained lines whose message contains Marker. */
	static TArray<UE::PlayCheckScene::FCapturedLogLineRef> DrainMarked(UE::PlayCheckScene::FLogSubscription& Subscription, const TCHAR* Marker, int64* OutDropped = nullptr);

private:
	TArray<TSharedPtr<UE::PlayCheckScene::FLogSubscription>> Subscriptions;
};

UCLASS()
class UPlayCheckSceneTest_CapturesLinesOnceForEverySubscriber : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Captures a line once, masked to its verbosity, for each subscriber that wants it")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_CapsTheQueueAndMarksCuts : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Caps the queue, counts what it drops, marks cut messages, and never queues unwanted categories")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_StopsDeliveringOnceUnsubscribed : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Stops delivering once unsubscribed, while another thread logs, and keeps what was queued")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_ReplacesAnExceptionsEchoes : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Captures a Blueprint exception once, in place of the lines the engine logs for it")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsExceptionsAndDrops : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records Blueprint exceptions, dropped lines and cut messages in both files")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_TallyFoldsAndCountsExceptionsOnce : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: The log tally folds identical lines and counts each Blueprint exception once")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_TimelineKeepsSharedLinesOnce : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: A timeline keeps a line every world of one process recorded once")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_CapturesARealScriptException : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Captures an exception the engine throws, through its own delegate")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_RecordsObjectNamesForLogJoins : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Records each actor's object name, so a Print String line joins its actor's frames")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UPlayCheckSceneTest_StopsLogLinesAtTheMemoryCap : public UPlayCheckSceneLogTestBase
{
	GENERATED_BODY()

public:
	virtual FText GetDisplayName_Implementation() const override { return FText::FromString(TEXT("PlayCheckScene: Stops writing log lines at MaxMemoryMB, not a whole burst past it, and says where")); }
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
