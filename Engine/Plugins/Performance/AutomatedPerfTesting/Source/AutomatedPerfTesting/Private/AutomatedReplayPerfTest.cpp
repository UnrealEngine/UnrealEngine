// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutomatedReplayPerfTest.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Misc/CommandLine.h"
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

		// Register delegate to be called when replay playback 
		// is complete. 
		FNetworkReplayDelegates::OnReplayPlaybackComplete.AddUObject(this, &ThisClass::OnReplayComplete);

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

	if (ReplayName.IsEmpty())
	{
		UE_LOG(LogAutomatedPerfTest, Error, TEXT("Replay name required!"));
		EndAutomatedPerfTest(1);
	}

	UE_LOG(LogAutomatedPerfTest, Log, TEXT("Replay Name: %s"), *ReplayName);
}

void UAutomatedReplayPerfTest::UnbindAllDelegates()
{
	FNetworkReplayDelegates::OnReplayPlaybackComplete.RemoveAll(this);
	Super::UnbindAllDelegates();
}

void UAutomatedReplayPerfTest::OnReplayComplete(UWorld* World)
{
	// We manually ensure we tear down and exit here the moment replay
	// playback is completed, otherwise it requires user input to exit. 
	// Also, if Replay is called with `ExitAfterReplay` it requests an 
	// exit on its own, which ends up skipping all the clean up work.
	// This avoids that as well. 
	constexpr bool bDelayedExitAfterTeardown = false; 
	TeardownTest(bDelayedExitAfterTeardown);
	Exit();
}
