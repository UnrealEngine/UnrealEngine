// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"
#include "MTFSpecParitySelfTests.generated.h"

// In-memory fixture driven by RunPath; records every hook and body it runs.
UCLASS()
class USpecParityHooksFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TArray<FString> Trace;

	virtual bool ShouldRunByDefault_Implementation() const override;
	virtual void Define() override;
};

// In-memory fixture whose root BeforeAll fails fatally; every covered It must then refuse to run.
UCLASS()
class USpecParityFailingBeforeAllFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TArray<FString> Trace;

	virtual bool ShouldRunByDefault_Implementation() const override;
	virtual void Define() override;
};

// In-memory fixture with two same-label sibling scopes and a sibling whose label extends another's past a dot.
UCLASS()
class USpecParityAliasedScopesFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TArray<FString> Trace;

	virtual bool ShouldRunByDefault_Implementation() const override;
	virtual void Define() override;
};

// In-memory fixture whose scope declares a BeforeAll after one of its Its.
UCLASS()
class USpecParityLateBeforeAllFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TArray<FString> Trace;

	virtual bool ShouldRunByDefault_Implementation() const override;
	virtual void Define() override;
};

// Pins BeforeAll / AfterAll ordering and once-per-scope semantics at the RunPath layer.
UCLASS()
class USelfTest_SpecParityContract_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	void Define() override;
};

// Default-on so the executor pipeline exercises the hooks, the engine latent queue and expected-message capture for real.
UCLASS()
class USpecParityPipelineFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual void Define() override;

	UPROPERTY(Transient)
	int32 BeforeAllCount = 0;

	UPROPERTY(Transient)
	bool bHooksAfterAllFired = false;

	UPROPERTY(Transient)
	bool bLatentCommandFinished = false;

	UPROPERTY(Transient)
	bool bAfterEachCommandRan = false;

	UPROPERTY(Transient)
	bool bAfterEachRanAfterFatalCommand = false;

	UPROPERTY(Transient)
	bool bAfterEachRanAfterAsyncFatal = false;

	UPROPERTY(Transient)
	bool bFatalCommandRaisedTheFailure = false;

	UPROPERTY(Transient)
	bool bTickerRaisedTheFailure = false;

	UPROPERTY(Transient)
	bool bAfterAllCommandRan = false;

	UPROPERTY(Transient)
	int32 LatentTicks = 0;
};

// Separate class so its short phase timeout stays away from the other parity Its.
UCLASS()
class USpecParityHangFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual bool ShouldSkip_Implementation(FString& OutReason) const override;
	virtual float GetPhaseTimeout_Implementation() const override;
	virtual void Define() override;

	UPROPERTY(Transient)
	bool bAfterEachRanAfterTimeout = false;

	UPROPERTY(Transient)
	bool bAfterEachRanAfterHardTimeout = false;
};

// Default-on; its last It skips itself so the scope's AfterAll runs under a skipped dispatch, whose outcome a sibling reads
// back through the engine's end-of-test event.
UCLASS()
class USpecParitySkippedItFixture : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual bool ShouldSkip_Implementation(FString& OutReason) const override;
	virtual void Define() override;

	UPROPERTY(Transient)
	bool bSkipNextDispatch = false;

	UPROPERTY(Transient)
	bool bSawSkippedDispatchEnd = false;

	UPROPERTY(Transient)
	bool bSkippedDispatchSucceeded = false;

	UPROPERTY(Transient)
	bool bSkippedDispatchCarriesXFailEntry = false;

private:
	FDelegateHandle TestEndHandle;
};
