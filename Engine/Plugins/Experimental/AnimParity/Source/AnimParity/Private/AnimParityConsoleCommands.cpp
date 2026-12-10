// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityComparison.h"
#include "AnimParityComponent.h"
#include "AnimParityLog.h"
#include "Animation/AnimInstance.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Parse.h"
#include "Templates/Function.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AnimParity::Private
{

// Accepts "UAF" for the pawn's own UAF components, or an anim class path.
bool ParseSystemChoice(const FString& InArgument, FSystemChoice& OutChoice)
{
	if (InArgument.Equals(TEXT("UAF"), ESearchCase::IgnoreCase))
	{
		OutChoice.Kind = ESystemKind::UAFOwnerComponents;
		return true;
	}

	UClass* const AnimClass = LoadClass<UAnimInstance>(nullptr, *InArgument);
	if (AnimClass == nullptr)
	{
		UE_LOGF(LogAnimParity, Warning, "'%ls' is neither UAF nor an anim instance class.", *InArgument);
		return false;
	}

	OutChoice.Kind = ESystemKind::AnimBlueprint;
	OutChoice.AnimClass = AnimClass;
	return true;
}

void ForEachLocalPawn(TFunctionRef<void(APawn&)> InCallback)
{
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		UWorld* const World = WorldContext.World();
		if (World == nullptr || !World->IsGameWorld())
		{
			continue;
		}

		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* const PlayerController = It->Get();
			if (PlayerController && PlayerController->IsLocalController())
			{
				if (APawn* const Pawn = PlayerController->GetPawn())
				{
					InCallback(*Pawn);
				}
			}
		}
	}
}

void StartOnLocalPawns(const TArray<FString>& InArgs)
{
	const FString Joined = FString::Join(InArgs, TEXT(" "));
	FString BaselineArgument;
	FString CandidateArgument;
	FParse::Value(*Joined, TEXT("Baseline="), BaselineArgument);
	if (!FParse::Value(*Joined, TEXT("Candidate="), CandidateArgument))
	{
		UE_LOGF(LogAnimParity, Warning, "Usage: AnimParity.Start Candidate=<UAF|AnimClassPath> [Baseline=<AnimClassPath>]");
		return;
	}

	FComparisonRequest Request;
	if (!ParseSystemChoice(CandidateArgument, Request.Candidate))
	{
		return;
	}
	if (!BaselineArgument.IsEmpty() && !ParseSystemChoice(BaselineArgument, Request.Baseline))
	{
		return;
	}

	ForEachLocalPawn([&Request](APawn& Pawn)
	{
		const UAnimParityComponent* const Component = StartComparison(Pawn, Request);
		if (Component == nullptr)
		{
			UE_LOGF(LogAnimParity, Display, "%ls is already being compared.", *Pawn.GetName());
			return;
		}

		const char* const Outcome = Component->IsComparing() ? "started" : Component->IsStartPending() ? "starts next frame" : "failed to start";
		UE_LOGF(LogAnimParity, Display, "Comparison %s on %ls.", Outcome, *Pawn.GetName());
	});
}

void StopOnLocalPawns()
{
	ForEachLocalPawn([](APawn& Pawn)
	{
		StopComparison(Pawn);
	});
}

FAutoConsoleCommand StartCommand(
	TEXT("AnimParity.Start"),
	TEXT("Compares two animation systems on every local player pawn. Candidate=<UAF|AnimClassPath> runs on a hidden shadow mesh. ")
	TEXT("Baseline=<AnimClassPath> replaces what animates the visible mesh; leave it out to measure that as it is."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&StartOnLocalPawns));

FAutoConsoleCommand StopCommand(
	TEXT("AnimParity.Stop"),
	TEXT("Ends the AnimParity comparison on every local player pawn and restores the visible mesh."),
	FConsoleCommandDelegate::CreateStatic(&StopOnLocalPawns));

} // namespace UE::AnimParity::Private
