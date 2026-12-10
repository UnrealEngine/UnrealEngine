// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Matrix.h"
#include "Math/Plane.h"
#include "Math/Vector.h"

#include "VerseViewportReplicationComponent.generated.h"

#define UE_API VERSEINPUT_API

struct FSceneViewProjectionData;

/**
 * Mirror of the fields FSceneView::DeprojectScreenToWorld / ProjectWorldToScreen
 * need from an FSceneViewProjectionData, sent from the owning client to the
 * server over an unreliable Server RPC.
 *
 * We ship the view-rotation and projection matrices verbatim out of
 * ULocalPlayer::GetProjectionData rather than rebuilding them on the server —
 * reconstruction can't reproduce post-GetProjectionData mutations (scene-view-
 * extension SetupViewProjectionMatrix hooks, OffCenterProjectionOffset, camera
 * modifiers) and that shows up as a "pulled-toward-center" bias on the
 * deprojected ray.
 *
 * Every field is individually UPROPERTY-tagged so Iris replication can reflect
 * the struct. FMatrix and FIntRect aren't USTRUCTs, so the matrices are split
 * into four FPlane rows each and the rect into two FIntPoints. Payload is
 * identical on the wire (~320 bytes).
 */
USTRUCT()
struct FVerseViewportSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	FVector ViewOrigin = FVector::ZeroVector;

	UPROPERTY() FPlane ViewRotationRow0 = FPlane(1, 0, 0, 0);
	UPROPERTY() FPlane ViewRotationRow1 = FPlane(0, 1, 0, 0);
	UPROPERTY() FPlane ViewRotationRow2 = FPlane(0, 0, 1, 0);
	UPROPERTY() FPlane ViewRotationRow3 = FPlane(0, 0, 0, 1);

	UPROPERTY() FPlane ProjectionRow0 = FPlane(1, 0, 0, 0);
	UPROPERTY() FPlane ProjectionRow1 = FPlane(0, 1, 0, 0);
	UPROPERTY() FPlane ProjectionRow2 = FPlane(0, 0, 1, 0);
	UPROPERTY() FPlane ProjectionRow3 = FPlane(0, 0, 0, 1);

	UPROPERTY()
	FIntPoint ConstrainedViewRectMin = FIntPoint::ZeroValue;

	UPROPERTY()
	FIntPoint ConstrainedViewRectMax = FIntPoint::ZeroValue;

	UPROPERTY()
	float DPIScale = 1.0f;

	// Helpers so call sites keep working with real FMatrix / FIntRect.
	void SetViewRotationMatrix(const FMatrix& In);
	void SetProjectionMatrix(const FMatrix& In);
	FMatrix GetViewRotationMatrix() const;
	FMatrix GetProjectionMatrix() const;

	void SetConstrainedViewRect(const FIntRect& In)
	{
		ConstrainedViewRectMin = In.Min;
		ConstrainedViewRectMax = In.Max;
	}
	FIntRect GetConstrainedViewRect() const
	{
		return FIntRect(ConstrainedViewRectMin, ConstrainedViewRectMax);
	}
};

/**
 * Replicates the client's scene view (origin/rotation/FOV/viewport/DPI) back to the
 * server so Verse-bound screen-space APIs can project and deproject without needing
 * a LocalPlayer on the server-side APlayerController.
 *
 * Eagerly attached as a default subobject on any APlayerController that wants to
 * support verse::player::{ProjectWorldToViewport, DeprojectViewportToWorld}. The
 * owning client ticks a snapshot to the server; the server reconstructs an
 * FSceneViewProjectionData and performs the math via FSceneView helpers.
 *
 * Server-side callers should ask the owning PC for this component:
 *     auto* ViewComp = PC->GetComponentByClass<UVerseViewportReplicationComponent>();
 */
UCLASS(ClassGroup = (Verse), meta = (BlueprintSpawnableComponent), MinimalAPI)
class UVerseViewportReplicationComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UVerseViewportReplicationComponent();

	// Server-side deproject using the last received client snapshot. Returns false
	// (and zeros the outputs) if no snapshot has arrived yet or the snapshot is
	// degenerate. Safe to call on a listen-server host — falls back to the
	// APlayerController's own LocalPlayer path when available.
	UE_API bool ServerDeprojectScreenPositionToWorld(float ScreenX, float ScreenY, FVector& OutOrigin, FVector& OutDirection) const;

	// Server-side project, mirroring ServerDeprojectScreenPositionToWorld.
	UE_API bool ServerProjectWorldLocationToScreen(const FVector& WorldLocation, FVector2D& OutScreenPos) const;

	// The DPI scale the client last reported. 1.0 if no snapshot is available yet.
	float GetReplicatedDPIScale() const { return Snapshot.DPIScale; }

	FIntPoint GetReplicatedViewportSize() const
	{
		const FIntRect Rect = Snapshot.GetConstrainedViewRect();
		return FIntPoint(Rect.Width(), Rect.Height());
	}

	bool HasServerSnapshot() const { return bHasServerSnapshot; }

protected:
	//~ Begin UActorComponent interface
	UE_API virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~ End UActorComponent interface

private:
	// Owner-client only. Reads the local scene view and populates Out. Returns
	// false if no LocalPlayer / ViewportClient is available yet (e.g. during
	// startup before the viewport is realized).
	bool Client_CaptureSnapshot(FVerseViewportSnapshot& Out) const;

	UFUNCTION(Server, Unreliable)
	UE_API void Server_SubmitViewSnapshot(const FVerseViewportSnapshot& InSnapshot);

	// Reconstruct FSceneViewProjectionData from the stored snapshot. Returns false
	// if the snapshot is unusable.
	bool BuildProjectionData(FSceneViewProjectionData& Out) const;

	// Returns true when running on the owning client (NM_Client, ListenServer host,
	// or Standalone) and the LocalPlayer has a viewport we can capture.
	bool IsClientSideCaptureAvailable() const;

	UPROPERTY(Transient)
	FVerseViewportSnapshot Snapshot;

	UPROPERTY(Transient)
	bool bHasServerSnapshot = false;
};

#undef UE_API
