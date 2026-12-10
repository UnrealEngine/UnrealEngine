// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseInputFunctionLibrary.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Player/VersePlayer.h"
#include "VerseInputLogging.h"
#include "VerseInputScreenSpaceFunctionLibrary.h"
#include "VersePlayerInput.h"

// VerseInput.Input.gen.ipp aggregates the bindings for every native function
// in the /Verse.org/Input module (GetPlayerInput, ProjectWorldToViewport,
// DeprojectViewportToWorld). It instantiates TOptional<verse::deproject_results>
// for DeprojectViewportToWorld's return-by-out-param, so the struct's full
// definition must be in scope here — VerseInputScreenSpaceFunctionLibrary.h
// owns it. Forgetting this include trips a "field has incomplete type" error
// on build-server targets where unity ordering parses this TU before the
// screen-space TU; locally it can mask itself when adaptive unity excludes
// the screen-space .cpp.
#include "VerseInput.Input.gen.ipp"

namespace verse::Input
{
	TNonNullPtr<verse::input_action> MakeInputAsset(
		TNonNullPtr<verse::input_action> Asset,
		verse::string const& Path)
	{
		Asset.Get()->SetAssetPath(VerseStringToFString(Path));
		if (const UWorld* World = Asset->GetWorld())
		{
			if (World->bIsWorldInitialized)
			{
				Asset->AddToGlobalReplicationList();
			}
		}
		return Asset;
	}

	TOptional<TNonNullPtr<verse::player_input>> GetPlayerInput(TNonNullPtr<verse::player> Player)
	{
		APlayerController* Controller = Player->GetPlayerController();
		// A player's controller has its PlayerState before Verse can see the player: AController::InitPlayerState runs in
		// the controller's PostInitializeComponents, and the player's agent is created later, in PostLogin. Falling back to
		// the controller here would split player_input across two owners.
		APlayerState* PlayerState = Controller ? Controller->PlayerState.Get() : nullptr;
		if (PlayerState == nullptr)
		{
			return {};
		}

		// Server only, where every player's controller exists. The component goes on the PlayerState rather than the
		// controller so that every client gets a copy for each player; another player's controller does not exist on a client.
		// TODO: the player_input object should just be a member property on the verse::player class itself
		// because you will always want it...
		verse::player_input* PlayerInput = PlayerState->GetComponentByClass<verse::player_input>();
		if (PlayerInput == nullptr)
		{
			PlayerInput = NewObject<verse::player_input>(PlayerState);

			// Must precede RegisterComponent, whose synchronous InitializeComponent can re-enter Server_OnScreenOrientationReceived.
			PlayerInput->InitializeScreenOrientationFields();

			PlayerInput->RegisterComponent();
		}

		return { PlayerInput };
	}

	// Binding for the Verse `VerseInput_TestPredictsPing` declared in PlayerInput.native.verse.
	// Diagnostic helper used to verify a <predicts> Verse function actually ran on a given node
	// (server / client[N] / standalone). Logs to LogVerseInput so the line is visible even when
	// LogVerse output is filtered. Reads NetMode from GWorld since <predicts> dispatch runs
	// inside an active world context.
	void VerseInput_TestPredictsPing()
	{
		const FString TimestampStr = FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M:%S.%s"));
		const ENetMode NetMode = GWorld ? GWorld->GetNetMode() : NM_MAX;
		UE_LOGF(LogVerseInput, Log,
			"[VerseInput_TestPredictsPing] [%ls] NetMode=%ls",
			*TimestampStr,
			*ToString(NetMode));
	}
}
