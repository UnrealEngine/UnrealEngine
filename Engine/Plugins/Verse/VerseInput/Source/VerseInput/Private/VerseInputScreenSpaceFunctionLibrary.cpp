// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseInputScreenSpaceFunctionLibrary.h"

#include "Engine/UserInterfaceSettings.h"
#include "GameFramework/PlayerController.h"
#include "Player/VersePlayer.h"
#include "SpatialMath/Vector3.h"
#include "SpatialMath/VerseScreenCoords.h"
#include "VerseInputLogging.h"
#include "VerseViewportReplicationComponent.h"

// VerseInput.Input.gen.ipp is intentionally NOT included here — it defines the
// per-module binding singleton (`VerseInput_Verse_org_Input_module_impl`) and
// must be included exactly once in the module. VerseInputFunctionLibrary.cpp
// owns that include; the project/deproject Verse bindings reference our
// definitions below by external linkage.
#include "Input.deproject_results.gen.ipp"

namespace verse::Input
{
	float GetViewportDPIScale(const APlayerController* PC)
	{
		if (!PC)
		{
			return 1.0f;
		}

		// Prefer the client-replicated DPI scale when we're on the server for a remote
		// player — the server can't compute DPI locally because GetViewportSize() depends
		// on a LocalPlayer/ViewportClient that only exists on the client.
		if (const UVerseViewportReplicationComponent* ViewComp = PC->GetComponentByClass<UVerseViewportReplicationComponent>();
			ViewComp && ViewComp->HasServerSnapshot())
		{
			return ViewComp->GetReplicatedDPIScale();
		}

		int32 ViewportSizeX = 0;
		int32 ViewportSizeY = 0;
		PC->GetViewportSize(ViewportSizeX, ViewportSizeY);
		return GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(ViewportSizeX, ViewportSizeY));
	}

	// Binding for the Verse `(Player:player).ProjectWorldToViewport` extension function (see PlayerInput.native.verse for public docs).
	// The `operator_U_2e..._U` mangling is the standard C++ name the verse compiler emits for
	// extension functions; see VerseUI/VerseUISceneGraph::operator_U_2eGetViewport_U for the same paradigm.
	//
	// Pipeline:
	//   1. Convert the Verse world position to UE world space via ToFVector (negates Y: Left→Right).
	//   2. Project to screen pixels via the UVerseViewportReplicationComponent on the PC —
	//      the component uses a client-replicated view snapshot so this works on a
	//      dedicated server too. Fails if the component is missing, the snapshot hasn't
	//      arrived, or the point is behind the camera.
	//   3. Hand the pixel position to VerseScreenCoords::PixelsToCm, which returns a vector3
	//      with {Forward=0, Left=+pixelX_cm, Up=-pixelY_cm} — the Up flip gives callers natural
	//      "upward is positive" semantics in screen space.
	void operator_U_2eProjectWorldToViewport_U(TNonNullPtr<player> Player, FVVector3 const& WorldPosition, TOptional<FVVector3>& OutResult)
	{
		APlayerController* PC = Player->GetPlayerController();
		if (!PC)
		{
			OutResult.Reset();
			return;
		}

		const UVerseViewportReplicationComponent* ViewComp = PC->GetComponentByClass<UVerseViewportReplicationComponent>();
		if (!ViewComp)
		{
			UE_LOGF(LogVerseInput, Error, "Player '%ls' --> Missing UVerseViewportReplicationComponent on PlayerController; ProjectWorldToViewport will fail.", *GetNameSafe(Player.Get()));
			OutResult.Reset();
			return;
		}

		FVector2D ScreenPos;
		if (!ViewComp->ServerProjectWorldLocationToScreen(VerseSpatialMath::ToFVector(WorldPosition), ScreenPos))
		{
			OutResult.Reset();
			return;
		}

		const float DPIScale = GetViewportDPIScale(PC);
		OutResult = VerseScreenCoords::PixelsToCm(ScreenPos, DPIScale);
	}

	// Binding for the Verse `(Player:player).DeprojectViewportToWorld` extension function (see PlayerInput.native.verse for public docs).
	//
	// Pipeline (inverse of ProjectWorldToViewport):
	//   1. CmToPixels reads Left as pixel X (+right) and negates Up back to pixel Y (+down),
	//      so callers supply a vector3 where Up has natural "upward" semantics.
	//   2. Deproject via the UVerseViewportReplicationComponent — which uses the
	//      client-replicated view snapshot so this works on a dedicated server.
	//   3. FromFVector converts both back to Verse world space, negating Y (Right→Left) for
	//      positions/directions (scalar components and axes-of-rotation use different helpers;
	//      these are directions, so FromFVector is correct).
	//
	// Leaves OutResult default-constructed ({0,0,0}, {0,0,0}) when the PC has no
	// viewport component, no snapshot yet, or the deproject math fails. The Verse
	// signature is <reads> (not <decides>), so there is no failure channel to callers.
	void operator_U_2eDeprojectViewportToWorld_U(TNonNullPtr<player> Player, FVVector3 const& ViewportPosition, deproject_results& OutResult)
	{
		APlayerController* PC = Player->GetPlayerController();
		if (!PC)
		{
			return;
		}

		const UVerseViewportReplicationComponent* ViewComp = PC->GetComponentByClass<UVerseViewportReplicationComponent>();
		if (!ViewComp)
		{
			UE_LOGF(LogVerseInput, Error, "Player '%ls' --> Missing UVerseViewportReplicationComponent on PlayerController; DeprojectViewportToWorld will return zeros.", *GetNameSafe(Player.Get()));
			return;
		}

		const float DPIScale = GetViewportDPIScale(PC);
		const FVector2D PixelPos = VerseScreenCoords::CmToPixels(ViewportPosition, DPIScale);

		FVector RayOrigin = FVector::ZeroVector;
		FVector RayDir = FVector::ZeroVector;
		const bool bSuccess = ViewComp->ServerDeprojectScreenPositionToWorld(PixelPos.X, PixelPos.Y, RayOrigin, RayDir);

		UE_CLOGF(!bSuccess, LogVerseInput, Error, "Player '%ls' --> ServerDeprojectScreenPositionToWorld failed (no client view snapshot yet?)", *GetNameSafe(Player.Get()));

		OutResult.Origin = VerseSpatialMath::FromFVector(RayOrigin);
		OutResult.Direction = VerseSpatialMath::FromFVector(RayDir);
	}
}
