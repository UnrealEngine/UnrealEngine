// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "PlayCheckDriveToolset.h"
#include "PlayCheckPlacement.h"
#include "PlayCheckPlayers.h"

#include <limits>

BEGIN_DEFINE_SPEC(FPlayCheckPlacementToolsetSpec,
	"AIAssistant.Toolsets.PlayCheck.PlacePlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// Runs PlacePlayer on Player and returns the error it completed with at once.
	FString PlaceAndGetError(const FPlayCheckPlayer& Player, const FVector& Location, const TOptional<FRotator>& Rotation, const int32 MaxFrames)
	{
		bool bCompleted = false;
		FString PlaceError;
		UE::PlayCheck::PlacePlayer(Player, Location, Rotation, MaxFrames, [&bCompleted, &PlaceError](const FPlayCheckPlacedPlayer&, const FString& Error)
		{
			bCompleted = true;
			PlaceError = Error;
		});
		TestTrue(TEXT("a refusal completes at once"), bCompleted);
		return PlaceError;
	}

END_DEFINE_SPEC(FPlayCheckPlacementToolsetSpec)

void FPlayCheckPlacementToolsetSpec::Define()
{
	It("refuses at once with nothing playing, and for several players", [this]()
	{
		if (!UE::PlayCheck::ListLivePlayers().IsEmpty())
		{
			AddError(FString::Printf(TEXT("a play session is live (%s) -- run this with no PIE session open"), *UE::PlayCheck::DescribeLivePlayers()));
			return;
		}
		const UPlayCheckPlaceAsyncResult* const NotPlaying = UPlayCheckDriveToolset::PlacePlayer(FVector(0.0, 0.0, 100.0));
		TestTrue(FString::Printf(TEXT("nothing playing (got: %s)"), *NotPlaying->Error), NotPlaying->bIsComplete && NotPlaying->Error.Contains(TEXT("Nothing is playing")));
		const UPlayCheckPlaceAsyncResult* const Several = UPlayCheckDriveToolset::PlacePlayer(FVector(0.0, 0.0, 100.0), TOptional<FRotator>(), 120,
			TOptional<TArray<int32>>(TArray<int32>{ 1, 2 }));
		TestTrue(FString::Printf(TEXT("several players (got: %s)"), *Several->Error), Several->bIsComplete && Several->Error.Contains(TEXT("places one player")));
	});

	It("refuses invalid arguments and the dedicated server before it touches anything", [this]()
	{
		FPlayCheckPlayer Client;
		Client.Number = 1;
		Client.Role = EPlayCheckPlayerRole::Client;
		AddExpectedMessagePlain(TEXT("PlacePlayer: refused"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 6);
		const double NaN = std::numeric_limits<double>::quiet_NaN();
		TestTrue(TEXT("a location that is not a number"), PlaceAndGetError(Client, FVector(NaN, 0.0, 0.0), TOptional<FRotator>(), 120).Contains(TEXT("Location must be finite")));
		TestTrue(TEXT("a location outside the world"), PlaceAndGetError(Client, FVector(0.0, 0.0, 1.0e14), TOptional<FRotator>(), 120).Contains(TEXT("Location must be finite")));
		TestTrue(TEXT("a rotation that is not a number"), PlaceAndGetError(Client, FVector::ZeroVector, FRotator(NaN, 0.0, 0.0), 120).Contains(TEXT("Rotation must be finite")));
		TestTrue(TEXT("no frames to wait"), PlaceAndGetError(Client, FVector::ZeroVector, TOptional<FRotator>(), 0).Contains(TEXT("MaxFrames must be in 1..600")));
		TestTrue(TEXT("too many frames to wait"), PlaceAndGetError(Client, FVector::ZeroVector, TOptional<FRotator>(), UE::PlayCheck::MaxPlacementFrames + 1).Contains(TEXT("MaxFrames must be in 1..600")));
		FPlayCheckPlayer Server;
		Server.Number = 0;
		Server.Role = EPlayCheckPlayerRole::DedicatedServer;
		TestTrue(TEXT("the dedicated server"), PlaceAndGetError(Server, FVector::ZeroVector, TOptional<FRotator>(), 120).Contains(TEXT("is the dedicated server")));
	});
}

#endif
