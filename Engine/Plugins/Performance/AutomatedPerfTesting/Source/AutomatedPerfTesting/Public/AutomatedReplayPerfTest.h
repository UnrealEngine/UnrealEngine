// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "Templates/SubclassOf.h"
#include "Engine/EngineTypes.h"
#include "Engine/DeveloperSettings.h"
#include "CoreMinimal.h"
#include "AutomatedPerfTestControllerBase.h"
#include "Net/Core/Connection/NetResult.h"
#include "Net/ReplayResult.h"

#include "AutomatedReplayPerfTest.generated.h"


UCLASS(BlueprintType, Config = Engine, DefaultConfig, DisplayName = "Automated Performance Testing | Replay")
class AUTOMATEDPERFTESTING_API UAutomatedReplayPerfTestProjectSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UAutomatedReplayPerfTestProjectSettings(const FObjectInitializer&);

	/** Gets the settings container name for the settings, either Project or Editor */
	virtual FName GetContainerName() const override { return FName("Project"); }
	/** Gets the category for the settings, some high level grouping like, Editor, Engine, Game...etc. */
	virtual FName GetCategoryName() const override { return FName("Plugins"); }

	/* Path to replay file to be used during Replay Perf Test */
	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Replay Perf Test")
	FString ReplayName;

	UPROPERTY(Config, EditAnywhere, BlueprintReadWrite, Category = "Replay Perf Test")
	EAutomatedPerfTestCSVOutputMode CSVOutputMode;
};

/**
 *
 */
UCLASS()
class AUTOMATEDPERFTESTING_API UAutomatedReplayPerfTest : public UAutomatedPerfTestControllerBase
{
	GENERATED_BODY()

public:
	// ~Begin UAutomatedPerfTestControllerBase Interface
	virtual FString GetTestID() override;
	virtual void SetupTest() override;

	UFUNCTION()
	virtual void RunTest() override;
	virtual void TeardownTest(bool bExitAfterTeardown = true) override;
	virtual void Exit() override;

protected:
	virtual void OnInit() override;
	virtual void UnbindAllDelegates() override;

	void OnReplayComplete(UWorld* World);
	void OnReplayFailure(UWorld* World, const UE::Net::TNetResult<EReplayResult>& Error);

private:
	FString ReplayName;
	bool	bIsReplayTriggered = false;
};
