// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutomationTestToolset.h"
#include "UObject/Object.h"

#include "AutomationTestToolsetTestBridge.generated.h"

UCLASS()
class UAutomationTestToolsetTestBridge : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void ChainDiscovery(UAsyncFunctionResult* CompletedResult)
	{
		check(CompletedResult);
		check(Toolset);
		ChainedDiscoveryResult = Toolset->DiscoverTests(true);
	}

	UFUNCTION()
	void ChainTestRun(UAsyncFunctionResult* CompletedResult)
	{
		check(CompletedResult);
		check(Toolset);
		ChainedRunResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		Toolset->SetPendingRunResult(ChainedRunResult, { TEXT("Chained.Test") });
	}

	void CompleteDiscovery()
	{
		check(Toolset);
		Toolset->CompleteDiscovery(true);
	}

	UToolCallAsyncResultAutomationTestRun* SetPendingTestRun()
	{
		check(Toolset);
		UToolCallAsyncResultAutomationTestRun* Result = NewObject<UToolCallAsyncResultAutomationTestRun>();
		Toolset->SetPendingRunResult(Result, { TEXT("Initial.Test") });
		return Result;
	}

	bool IsChainedRunStatePending() const
	{
		check(Toolset);
		return Toolset->PendingRunResult.Get() == ChainedRunResult.Get() && Toolset->RunningTestNames.Contains(TEXT("Chained.Test"));
	}

	void CompleteTestRun()
	{
		check(Toolset);
		Toolset->CompleteTestRun();
	}

	UPROPERTY()
	TObjectPtr<UAutomationTestToolset> Toolset;

	UPROPERTY()
	TObjectPtr<UAsyncFunctionResultBool> ChainedDiscoveryResult;

	UPROPERTY()
	TObjectPtr<UToolCallAsyncResultAutomationTestRun> ChainedRunResult;
};
