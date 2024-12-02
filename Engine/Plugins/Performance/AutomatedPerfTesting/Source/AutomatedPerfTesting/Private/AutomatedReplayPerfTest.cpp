// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutomatedReplayPerfTest.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/GameModeBase.h"

#include "AutomatedPerfTesting.h"
#include "AutomatedPerfTestProjectSettings.h"

UAutomatedReplayPerfTestProjectSettings::UAutomatedReplayPerfTestProjectSettings(const FObjectInitializer& Initializer)
	: Super(Initializer)
	, CSVOutputMode(EAutomatedPerfTestCSVOutputMode::Separate)
{
}

FString UAutomatedReplayPerfTest::GetTestID()
{
	return Super::GetTestID() + "_Replay";
}

void UAutomatedReplayPerfTest::SetupTest()
{
	if (UWorld* World = GetWorld())
	{
		// If this is true, it usually means replay is already 
		// running and has loaded a new map and SetupTest is
		// being called again on World OnBeginPlay
		if (bIsReplayTriggered)
		{
			// We need to ensure we have the right Game Mode instance
			// after transitioning between worlds.
			SetupGameModeInstance();
			bIsReplayTriggered = false;
			return;
		}

		Super::SetupTest();

		// Register delegates to be called when replay playback is 
		// complete or if there is a failure for some reason.
		FNetworkReplayDelegates::OnReplayPlaybackComplete.AddUObject(this, &ThisClass::OnReplayComplete);
		FNetworkReplayDelegates::OnReplayPlaybackFailure.AddUObject(this, &ThisClass::OnReplayFailure);

		UE_LOG(LogAutomatedPerfTest, Log, TEXT("Starting Replay Perf Test"));
		RunTest();
	}
	else
	{
		UE_LOG(LogAutomatedPerfTest, Error, TEXT("Invalid World when starting AutomatedReplayPerfTest, exiting..."));
		EndAutomatedPerfTest(1);
	}
}

void UAutomatedReplayPerfTest::RunTest()
{
	Super::RunTest();

	UWorld* World = GetWorld();
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	if (GameInstance)
	{
		bIsReplayTriggered = GameInstance->PlayReplay(ReplayName);
	}

	if (!bIsReplayTriggered)
	{
		UE_LOG(LogAutomatedPerfTest, Error, TEXT("Could not start Replay Perf Test"));
		EndAutomatedPerfTest(1);
	}
}

void UAutomatedReplayPerfTest::TeardownTest(bool bExitAfterTeardown)
{
	Super::TeardownTest(bExitAfterTeardown);
}

void UAutomatedReplayPerfTest::Exit()
{
	Super::Exit();
}

void UAutomatedReplayPerfTest::OnInit()
{
	Super::OnInit();

	UE_LOG(LogAutomatedPerfTest, Log, TEXT("AutomatedReplayPerfTest::OnInit"));

	const UAutomatedReplayPerfTestProjectSettings* Settings = GetDefault<UAutomatedReplayPerfTestProjectSettings>();
	SetCSVOutputMode(Settings->CSVOutputMode);

	FString CmdReplayName;
	FParse::Value(FCommandLine::Get(), TEXT("AutomatedPerfTest.ReplayPerfTest.ReplayName="), CmdReplayName);
	ReplayName = CmdReplayName.IsEmpty() ? Settings->ReplayName : CmdReplayName; // Command Line takes precedence

	bool bReplayExists = FPaths::FileExists(ReplayName);
	if (ReplayName.IsEmpty() || !bReplayExists)
	{
		UE_LOG(LogAutomatedPerfTest, Error, TEXT("Replay not found:%s"), *ReplayName);
		EndAutomatedPerfTest(1);
	}

	UE_LOG(LogAutomatedPerfTest, Log, TEXT("Replay Name: %s"), *ReplayName);
}

void UAutomatedReplayPerfTest::UnbindAllDelegates()
{
	FNetworkReplayDelegates::OnReplayPlaybackComplete.RemoveAll(this);
	FNetworkReplayDelegates::OnReplayPlaybackFailure.RemoveAll(this);
	Super::UnbindAllDelegates();
}

void UAutomatedReplayPerfTest::OnReplayComplete(UWorld* World)
{
	// We manually ensure we tear down and exit here the moment replay
	// playback is completed, otherwise it requires user input to exit. 
	constexpr bool bDelayedExitAfterTeardown = true; 
	TeardownTest(bDelayedExitAfterTeardown);
}

void UAutomatedReplayPerfTest::OnReplayFailure(UWorld* World, const UE::Net::TNetResult<EReplayResult>& Error)
{
	UE_LOG(LogAutomatedPerfTest, Error, TEXT("Replay playback error: %s"), *Error.GetErrorContext());

	// End replay run with failure error code. 
	constexpr int32 ErrorCode = 1;
	EndAutomatedPerfTest(ErrorCode);
}
