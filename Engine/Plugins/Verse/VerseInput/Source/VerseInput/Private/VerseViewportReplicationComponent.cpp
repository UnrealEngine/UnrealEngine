// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseViewportReplicationComponent.h"

#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/UserInterfaceSettings.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

namespace VerseViewportCVars
{
	TAutoConsoleVariable<float> CVar_ReplicationFrequency(
		TEXT("Verse.Viewport.ReplicationFrequency"),
		0.1f,
		TEXT("Minimum seconds between client→server viewport snapshot replications. 0 or lower sends every frame."));
}

void FVerseViewportSnapshot::SetViewRotationMatrix(const FMatrix& In)
{
	ViewRotationRow0 = FPlane(In.M[0][0], In.M[0][1], In.M[0][2], In.M[0][3]);
	ViewRotationRow1 = FPlane(In.M[1][0], In.M[1][1], In.M[1][2], In.M[1][3]);
	ViewRotationRow2 = FPlane(In.M[2][0], In.M[2][1], In.M[2][2], In.M[2][3]);
	ViewRotationRow3 = FPlane(In.M[3][0], In.M[3][1], In.M[3][2], In.M[3][3]);
}

void FVerseViewportSnapshot::SetProjectionMatrix(const FMatrix& In)
{
	ProjectionRow0 = FPlane(In.M[0][0], In.M[0][1], In.M[0][2], In.M[0][3]);
	ProjectionRow1 = FPlane(In.M[1][0], In.M[1][1], In.M[1][2], In.M[1][3]);
	ProjectionRow2 = FPlane(In.M[2][0], In.M[2][1], In.M[2][2], In.M[2][3]);
	ProjectionRow3 = FPlane(In.M[3][0], In.M[3][1], In.M[3][2], In.M[3][3]);
}

FMatrix FVerseViewportSnapshot::GetViewRotationMatrix() const
{
	return FMatrix(ViewRotationRow0, ViewRotationRow1, ViewRotationRow2, ViewRotationRow3);
}

FMatrix FVerseViewportSnapshot::GetProjectionMatrix() const
{
	return FMatrix(ProjectionRow0, ProjectionRow1, ProjectionRow2, ProjectionRow3);
}

UVerseViewportReplicationComponent::UVerseViewportReplicationComponent()
{
	SetIsReplicatedByDefault(true);
	bWantsInitializeComponent = true;
	bAutoActivate = true;

	constexpr bool bShouldTick = true;

	PrimaryComponentTick.bStartWithTickEnabled = bShouldTick;
	PrimaryComponentTick.bCanEverTick = bShouldTick;
	// No reason to tick on a dedicated server — we only produce snapshots on the client.
	PrimaryComponentTick.bAllowTickOnDedicatedServer = false;
	// Capture late so any camera movement this frame is included in the snapshot.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;

	PrimaryComponentTick.TickInterval = VerseViewportCVars::CVar_ReplicationFrequency.GetValueOnAnyThread();
}

void UVerseViewportReplicationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	// No UPROPERTY(Replicated) fields — snapshots travel via an unreliable Server RPC,
	// not property replication.
}

bool UVerseViewportReplicationComponent::IsClientSideCaptureAvailable() const
{
	const APlayerController* PC = GetOwner<APlayerController>();
	if (!PC)
	{
		return false;
	}
	const ULocalPlayer* LP = PC->GetLocalPlayer();
	return LP && LP->ViewportClient;
}

void UVerseViewportReplicationComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!IsClientSideCaptureAvailable())
	{
		return;
	}

	FVerseViewportSnapshot NewSnapshot;
	if (!Client_CaptureSnapshot(NewSnapshot))
	{
		return;
	}

	// Store locally so a listen-server host also has a valid snapshot without
	// round-tripping through the RPC.
	Snapshot = NewSnapshot;
	bHasServerSnapshot = true;

	const APlayerController* PC = GetOwner<APlayerController>();
	if (PC && PC->GetNetMode() == NM_Client)
	{
		Server_SubmitViewSnapshot(NewSnapshot);
	}
}

bool UVerseViewportReplicationComponent::Client_CaptureSnapshot(FVerseViewportSnapshot& Out) const
{
	APlayerController* PC = GetOwner<APlayerController>();
	if (!PC)
	{
		return false;
	}
	ULocalPlayer* LP = PC->GetLocalPlayer();
	if (!LP || !LP->ViewportClient)
	{
		return false;
	}

	FSceneViewProjectionData PD;
	if (!LP->GetProjectionData(LP->ViewportClient->Viewport, PD))
	{
		return false;
	}

	const FIntRect& ConstrainedRect = PD.GetConstrainedViewRect();
	if (ConstrainedRect.Width() <= 0 || ConstrainedRect.Height() <= 0)
	{
		return false;
	}

	// Copy the matrices verbatim so the server deprojects with the exact view the
	// client rendered — including any scene-view-extension / camera-modifier
	// mutations that a reconstruction from FOV + rotation can't reproduce.
	Out.ViewOrigin = PD.ViewOrigin;
	Out.SetViewRotationMatrix(PD.ViewRotationMatrix);
	Out.SetProjectionMatrix(PD.ProjectionMatrix);
	Out.SetConstrainedViewRect(ConstrainedRect);

	// DPI scale must match what UInputModifierScreenSpaceMousePosition uses on the
	// client — which takes size from APlayerController::GetViewportSize (the full
	// game viewport, not the constrained subrect).
	int32 FullViewportX = ConstrainedRect.Width();
	int32 FullViewportY = ConstrainedRect.Height();
	PC->GetViewportSize(FullViewportX, FullViewportY);
	Out.DPIScale = GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(FullViewportX, FullViewportY));
	return true;
}

void UVerseViewportReplicationComponent::Server_SubmitViewSnapshot_Implementation(const FVerseViewportSnapshot& InSnapshot)
{
	Snapshot = InSnapshot;
	bHasServerSnapshot = true;
}

bool UVerseViewportReplicationComponent::BuildProjectionData(FSceneViewProjectionData& Out) const
{
	if (!bHasServerSnapshot)
	{
		return false;
	}
	const FIntRect ConstrainedRect = Snapshot.GetConstrainedViewRect();
	if (ConstrainedRect.Width() <= 0 || ConstrainedRect.Height() <= 0)
	{
		return false;
	}

	// Matrices come straight out of the client's ULocalPlayer::GetProjectionData
	// result — no reconstruction.
	Out.ViewOrigin = Snapshot.ViewOrigin;
	Out.ViewRotationMatrix = Snapshot.GetViewRotationMatrix();
	Out.ProjectionMatrix = Snapshot.GetProjectionMatrix();
	Out.SetViewRectangle(ConstrainedRect);
	Out.SetConstrainedViewRectangle(ConstrainedRect);
	return true;
}

bool UVerseViewportReplicationComponent::ServerDeprojectScreenPositionToWorld(float ScreenX, float ScreenY, FVector& OutOrigin, FVector& OutDirection) const
{
	// Listen-server host / standalone short-circuit: the PC has a real LocalPlayer,
	// so the stock Engine path works and is a frame fresher than our snapshot.
	if (const APlayerController* PC = GetOwner<APlayerController>())
	{
		if (const ULocalPlayer* LP = PC->GetLocalPlayer(); LP && LP->ViewportClient)
		{
			return PC->DeprojectScreenPositionToWorld(ScreenX, ScreenY, OutOrigin, OutDirection);
		}
	}

	FSceneViewProjectionData PD;
	if (!BuildProjectionData(PD))
	{
		OutOrigin = FVector::ZeroVector;
		OutDirection = FVector::ZeroVector;
		return false;
	}

	const FMatrix InvViewProj = PD.ComputeViewProjectionMatrix().InverseFast();
	FSceneView::DeprojectScreenToWorld(FVector2D(ScreenX, ScreenY), PD.GetConstrainedViewRect(), InvViewProj, OutOrigin, OutDirection);
	return true;
}

bool UVerseViewportReplicationComponent::ServerProjectWorldLocationToScreen(const FVector& WorldLocation, FVector2D& OutScreenPos) const
{
	if (const APlayerController* PC = GetOwner<APlayerController>())
	{
		if (const ULocalPlayer* LP = PC->GetLocalPlayer(); LP && LP->ViewportClient)
		{
			return PC->ProjectWorldLocationToScreen(WorldLocation, OutScreenPos, /*bPlayerViewportRelative=*/false);
		}
	}

	FSceneViewProjectionData PD;
	if (!BuildProjectionData(PD))
	{
		OutScreenPos = FVector2D::ZeroVector;
		return false;
	}

	const FMatrix ViewProj = PD.ComputeViewProjectionMatrix();
	return FSceneView::ProjectWorldToScreen(WorldLocation, PD.GetConstrainedViewRect(), ViewProj, OutScreenPos);
}
