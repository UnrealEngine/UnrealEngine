// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor/ObjectPositioning.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "ActorFactories/ActorFactory.h" // FindActorAlignmentRotation
#include "CollisionQueryParams.h"
#include "Components/ModelComponent.h"
#include "Components/ShapeComponent.h"
#include "Editor.h" // GEditor
#include "Editor/EditorPerProjectUserSettings.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h" // FViewportCursorLocation
#include "Elements/Framework/TypedElementList.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "GameFramework/Volume.h"
#include "LandscapeComponent.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "PrimitiveSceneProxy.h"
#include "SceneView.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Subsystems/EditorElementSubsystem.h"
#include "Subsystems/PlacementSubsystem.h"
#include "UnrealWidgetFwd.h"

namespace ObjectPositioningLocals
{
	bool bCVarAllowNonPrimitiveComponentHits = true;
	FAutoConsoleVariableRef CVarAllowNonPrimitiveComponentHits(
		TEXT("PlacementMode.AllowNonPrimitiveComponentHits"),
		bCVarAllowNonPrimitiveComponentHits,
		TEXT("When raycasting the world in placement mode, allow hits of physics objects that are not tied to a UPrimitiveComponent (to work with non-actor workflows)."));

	bool bUseDepthAsDropFallback = true;
	FAutoConsoleVariableRef CVarUseDepthAsDropFallback(
		TEXT("PlacementMode.UseDepthAsDropFallback"),
		bUseDepthAsDropFallback,
		TEXT("When enabled, if a drag-drop placement or drop-to-floor trace finds no physics hit (or one that is suspiciously distant), "
			"fall back to a depth-buffer sample instead. Intended for levels without collision."),
		ECVF_Default);

	float DepthFallbackSuspiciousHitDistance = 1000000.f;
	FAutoConsoleVariableRef CVarDepthFallbackSuspiciousHitDistance(
		TEXT("PlacementMode.DepthFallbackSuspiciousHitDistance"),
		DepthFallbackSuspiciousHitDistance,
		TEXT("When PlacementMode.UseDepthAsDropFallback is enabled, the distance (in unreal units) at which we should consider trying "
			"a depth buffer fallback. Can be set high just to catch case of a queryable sky sphere, or low to usually compare against the "
			"fallback in a level with a mix of queryable and non-queryable objects."),
		ECVF_Default);

	float DepthFallbackRelativeDifferenceThreshold = 0.05f;
	FAutoConsoleVariableRef CVarDepthFallbackRelativeDifferenceThreshold(
		TEXT("PlacementMode.DepthFallbackRelativeDifferenceThreshold"),
		DepthFallbackRelativeDifferenceThreshold,
		TEXT("When PlacementMode.UseDepthAsDropFallback is enabled and physics trace hit distance is at least "
			"PlacementMode.DepthFallbackSuspiciousHitDistance, what proportion closer the depth test should be "
			"to be taken instead of the physics hit."),
		ECVF_Default);

	struct FPrimitiveOwner
	{
		TWeakObjectPtr<UObject> Object = nullptr;
		bool bConsiderForPlacementWhenHidden = false;
	};
	
	/**
	 * Prunes list of hit results for object positioning calculations based on conditions that could be tested
	 * on the game thread and returns a list of primitives for the remaining this.
	 * @note If a non-primitive based hit is found and bCVarAllowNonPrimitiveComponentHits is true then
     * an empty weak obj ptr will be added to the result to represent the hit.
	 */
	TArray<FPrimitiveOwner> FilterHitsGameThread(TArray<FHitResult>& InOutHits)
	{
		check(IsInGameThread() || IsInParallelGameThread());
		TArray<FPrimitiveOwner> PrimitiveOwners;
		PrimitiveOwners.Reserve(InOutHits.Num());

		InOutHits.RemoveAll([&PrimitiveOwners](const FHitResult& Hit)
		{
			if (Hit.bStartPenetrating)
			{
				return true;
			}

			const FActorInstanceHandle& HitObjHandle = Hit.HitObjectHandle;

			// Try and find a primitive component for the hit
			UPrimitiveComponent* PrimitiveComponent = Hit.GetComponent();

			if (!PrimitiveComponent)
			{
				PrimitiveComponent = Cast<UPrimitiveComponent>(HitObjHandle.GetRootComponent());		
			}
			if (PrimitiveComponent && PrimitiveComponent->IsA(ULandscapeHeightfieldCollisionComponent::StaticClass()))
			{
				PrimitiveComponent = CastChecked<ULandscapeHeightfieldCollisionComponent>(PrimitiveComponent)->GetRenderComponent();
			}

			FPrimitiveOwner Owner;
			if (!PrimitiveComponent)
			{
				// If we don't have a primitive component, either ignore the hit, or pass it through if the CVar is set appropriately.
				// If we pass the hit through, we still need to add an entry to the WeakPrimitives list to make sure that
				// we have an entry for each hit index.
				if (!bCVarAllowNonPrimitiveComponentHits)
				{
					// Filter out the hit if the CVar didn't allow it.
					return true;
				}

				Owner = { Hit.PhysicsObjectOwner.Get(), false };
			}
			else
			{
				// Ignore volumes and shapes
				if (HitObjHandle.DoesRepresentClass(AVolume::StaticClass()))
				{
					return true;
				}

				if (PrimitiveComponent->IsA(UShapeComponent::StaticClass()))
				{
					return true;
				}

				Owner = { PrimitiveComponent, (bool)PrimitiveComponent->bConsiderForActorPlacementWhenHidden };
			}

			if (!Owner.Object.IsValid())
			{
				return true;
			}
				
			PrimitiveOwners.Add(MoveTemp(Owner));
			return false;
		});

		return MoveTemp(PrimitiveOwners);
	}

	
	/** Check to see if the specified hit result should be ignored from object positioning calculations for the specified scene view */
	bool IsHitIgnoredRenderingThread(const FPrimitiveOwner& InPrimitiveOwner, const FSceneView& InSceneView)
	{
		// We're using the SceneProxy and ViewRelevance here, we should execute from the render thread
		check(IsInParallelRenderingThread());

		const IPrimitiveComponent* PrimitiveComponent = TComponentInterfaceProvider<IPrimitiveComponent>::Provides(InPrimitiveOwner.Object.Get());

		// Only use this component if it is visible in the specified scene views
		bool bIsRenderedOnScreen = false;
		bool bIgnoreTranslucentPrimitive = false;
		const bool bConsiderInvisibleComponentForPlacement = PrimitiveComponent && InPrimitiveOwner.bConsiderForPlacementWhenHidden;

		if (PrimitiveComponent && PrimitiveComponent->GetSceneProxy())
		{
			// Only use this component if it is visible in the specified scene views
			const FPrimitiveViewRelevance ViewRelevance = PrimitiveComponent->GetSceneProxy()->GetViewRelevance(&InSceneView);
			// BSP is a bit special in that its bDrawRelevance is false even when drawn as wireframe because InSceneView.Family->EngineShowFlags.BSPTriangles is off
			bIsRenderedOnScreen = ViewRelevance.bDrawRelevance || (InPrimitiveOwner.Object->IsA(UModelComponent::StaticClass()) && InSceneView.Family->EngineShowFlags.As<FPrimitiveShowFlags>().BSP);
			bIgnoreTranslucentPrimitive = ViewRelevance.HasTranslucency() && !GetDefault<UEditorPerProjectUserSettings>()->bAllowSelectTranslucent;
		}

		return (!bIsRenderedOnScreen && !bConsiderInvisibleComponentForPlacement) || bIgnoreTranslucentPrimitive;
	}
}


UE::Positioning::FObjectPositioningTraceResult UE::Positioning::TraceWorldForPositionWithDefault(const FViewportCursorLocation& Cursor, const FSceneView& View, FCollisionQueryParams* CollisionQueryParams)
{
	FObjectPositioningTraceResult Results = TraceWorldForPosition(Cursor, View, CollisionQueryParams);
	if (Results.State == FObjectPositioningTraceResult::Failed)
	{
		Results.State = FObjectPositioningTraceResult::Default;

		// And put it in front of the camera
		const float DistanceMultiplier = (Cursor.GetViewportType() == LVT_Perspective) ? GetDefault<ULevelEditorViewportSettings>()->BackgroundDropDistance : 0.0f;
		Results.Location = Cursor.GetOrigin() + Cursor.GetDirection() * DistanceMultiplier;
	}
	return Results;
}

UE::Positioning::FObjectPositioningTraceResult UE::Positioning::TraceWorldForPosition(const FViewportCursorLocation& Cursor, const FSceneView& View, FCollisionQueryParams* CollisionQueryParams)
{
	const auto* ViewportClient = Cursor.GetViewportClient();
	const auto ViewportType = ViewportClient->GetViewportType();

	// Start with a ray that encapsulates the entire world
	FVector RayStart = Cursor.GetOrigin();
	if (ViewportType == LVT_OrthoXY || ViewportType == LVT_OrthoXZ || ViewportType == LVT_OrthoYZ ||
		ViewportType == LVT_OrthoNegativeXY || ViewportType == LVT_OrthoNegativeXZ || ViewportType == LVT_OrthoNegativeYZ)
	{
		RayStart -= Cursor.GetDirection() * HALF_WORLD_MAX / 2;
	}

	const FVector RayEnd = RayStart + Cursor.GetDirection() * HALF_WORLD_MAX;
	return TraceWorldForPosition(*ViewportClient->GetWorld(), View, RayStart, RayEnd, CollisionQueryParams);
}

UE::Positioning::FObjectPositioningTraceResult UE::Positioning::TraceWorldForPosition(const UWorld& InWorld, const FSceneView& InSceneView, const FVector& RayStart, const FVector& RayEnd, FCollisionQueryParams* CollisionQueryParams)
{
	using namespace ObjectPositioningLocals;

	TArray<FHitResult> Hits;

	FCollisionQueryParams Params;
	if (CollisionQueryParams)
	{
		Params = *CollisionQueryParams;
	}
	Params.TraceTag = SCENE_QUERY_STAT(DragDropTrace);
	Params.bTraceComplex = true;

	FObjectPositioningTraceResult Results;
	if (InWorld.LineTraceMultiByObjectType(Hits, RayStart, RayEnd, FCollisionObjectQueryParams(FCollisionObjectQueryParams::InitType::AllObjects), Params))
	{
		{
			// Filter out anything that should be ignored based on information accessible on the game thread
			// and build list of remaining weak primitive components that need to be filtered on the rendering thread 
			TArray<FPrimitiveOwner> PrimitiveOwners = FilterHitsGameThread(Hits);
			ensure(Hits.Num() == PrimitiveOwners.Num());

			// Send IsHitIgnoredRenderingThread on the render thread since we're accessing view relevance
			ENQUEUE_RENDER_COMMAND(TraceWorldForPosition_FilterHitsByViewRelevance)(
				[&Hits, &PrimitiveOwners, &InSceneView](FRHICommandListImmediate& RHICmdList)
				{
					// Filter out anything that should be ignored
					int32 Index = 0;
					Hits.RemoveAll([&Index, &InSceneView, &PrimitiveOwners](const FHitResult&)
					{
						return IsHitIgnoredRenderingThread(PrimitiveOwners[Index++], InSceneView);
					});
				}
			);
			
			// We need the result to come back before continuing
			FRenderCommandFence Fence;
			Fence.BeginFence();
			Fence.Wait();
		}

		// Go through all hits and find closest
		double ClosestHitDistanceSqr = std::numeric_limits<double>::max();

		for (const FHitResult& Hit : Hits)
		{
			const double DistanceToHitSqr = (Hit.ImpactPoint - RayStart).SizeSquared();
			if (DistanceToHitSqr < ClosestHitDistanceSqr)
			{
				ClosestHitDistanceSqr = DistanceToHitSqr;
				Results.Location = Hit.Location;
				Results.SurfaceNormal = Hit.Normal.GetSafeNormal();
				Results.State = FObjectPositioningTraceResult::HitSuccess;
				Results.HitObject = Hit.HitObjectHandle.GetManagingActor();
			}
		}
	}

	return Results;
}

bool UE::Positioning::ShouldUseDepthFallback()
{
	return ObjectPositioningLocals::bUseDepthAsDropFallback;
}

double UE::Positioning::GetDepthFallbackSuspiciousHitDistance()
{
	return ObjectPositioningLocals::DepthFallbackSuspiciousHitDistance;
}

float UE::Positioning::GetDepthFallbackRelativeDifferenceThreshold()
{
	return ObjectPositioningLocals::DepthFallbackRelativeDifferenceThreshold;
}

bool UE::Positioning::ConditionallyApplyDepthDropFallback(
	const FViewportCursorLocation& Cursor,
	const FSceneView& View,
	UWorld* World,
	TFunctionRef<void(TSet<FPrimitiveComponentId>&)> GatherIgnorePrimitiveIds,
	TSharedPtr<FDepthCapture>& InOutDepthCapture,
	FObjectPositioningTraceResult& TraceResult)
{
	if (!ShouldUseDepthFallback() || !View.IsPerspectiveProjection())
	{
		return false;
	}

	// We use the fallback whenever we fail to hit anything, or whenever what we hit seems too far away (e.g.
	//  we might be hitting a queryable skysphere behind non-queryable objects)
	const double HitDistance = TraceResult.State == FObjectPositioningTraceResult::HitSuccess ?
		(TraceResult.Location - Cursor.GetOrigin()).Size() : TNumericLimits<double>::Max();
	if (HitDistance < GetDepthFallbackSuspiciousHitDistance())
	{
		return false;
	}

	const FIntPoint ViewportSize = View.UnscaledViewRect.Size();
	if (ViewportSize.X <= 0 || ViewportSize.Y <= 0)
	{
		return false;
	}

	// We can't actually use View.FOV for our FOV because that could mean vertical or horizontal depending on editor
	//  settings, whereas capture component expects horizontal. So derive the horizontal value instead.
	const float HorizontalFOVDegrees = FMath::RadiansToDegrees(2 * FMath::Atan(View.ViewMatrices.GetTanHalfFov().X));
	if (HorizontalFOVDegrees <= 0 || HorizontalFOVDegrees >= 180)
	{
		return false;
	}

	// If we got a cached depth buffer, make sure that it actually matches our camera position (e.g. there
	//  hasn't been a camera dolly via mouse wheel while dragging).
	if (InOutDepthCapture && !InOutDepthCapture->MatchesCameraPose(View.ViewLocation, View.ViewRotation, HorizontalFOVDegrees))
	{
		InOutDepthCapture.Reset();
	}

	// Initialize our depth capture if we don't have one already (or it didn't match)
	if (!InOutDepthCapture)
	{
		UPlacementSubsystem* PlacementSubsystem = GEditor ? GEditor->GetEditorSubsystem<UPlacementSubsystem>() : nullptr;
		if (!PlacementSubsystem)
		{
			return false;
		}

		// Downscaled from the live viewport because this is a "good enough" fallback
		constexpr int32 CaptureDownscale = 4;

		UPlacementSubsystem::FDepthCaptureParams Params;
		Params.World = World;
		Params.CameraLocation = View.ViewLocation;
		Params.CameraRotation = View.ViewRotation;
		Params.FOVDegrees = HorizontalFOVDegrees;
		Params.Resolution = FIntPoint(
			FMath::Max(ViewportSize.X / CaptureDownscale, 1),
			FMath::Max(ViewportSize.Y / CaptureDownscale, 1));

		GatherIgnorePrimitiveIds(Params.IgnorePrimitiveIds);

		InOutDepthCapture = PlacementSubsystem->GetSynchronousDepthCapture(Params);

		if (!InOutDepthCapture)
		{
			// If we failed to get a depth capture, let's store an empty one with an explicit Failed
			//  status but matching view information so that we don't try to recreate it for the rest 
			//  of the drag.
			InOutDepthCapture = MakeShared<FDepthCapture>(Params.CameraLocation, Params.CameraRotation, Params.FOVDegrees);
		}
	}

	if (!InOutDepthCapture || InOutDepthCapture->GetStatus() != FDepthCapture::EStatus::Ready)
	{
		return false;
	}

	// Clamped to match FSceneView::CursorToScreen, which clamps the cursor to the view rect when building
	//  the ray, so that a cursor out in the letterbox bars samples the same place the ray points at.
	const FIntPoint& CursorPos = Cursor.GetCursorPos();
	const FVector2D ViewportUV(
		FMath::Clamp((static_cast<double>(CursorPos.X) - View.UnscaledViewRect.Min.X) / ViewportSize.X, 0.0, 1.0),
		FMath::Clamp((static_cast<double>(CursorPos.Y) - View.UnscaledViewRect.Min.Y) / ViewportSize.Y, 0.0, 1.0));

	double DepthAlongViewDirection = 0.0;
	if (!InOutDepthCapture->GetDepth(ViewportUV, DepthAlongViewDirection))
	{
		return false;
	}

	// The depth we read out is actually along the capture camera's view axis. Convert to depth along
	//  cursor ray.
	const FVector CaptureForward = View.ViewRotation.Vector();
	const double CosAngle = FVector::DotProduct(Cursor.GetDirection(), CaptureForward);
	if (CosAngle <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const double DistanceAlongRay = DepthAlongViewDirection / CosAngle;

	const FVector HitLocation = Cursor.GetOrigin() + Cursor.GetDirection() * DistanceAlongRay;

	// If we got to here, we have a hit location. See if we should accept it.
	if (TraceResult.State != FObjectPositioningTraceResult::HitSuccess
		|| (HitDistance - DistanceAlongRay) / HitDistance >= GetDepthFallbackRelativeDifferenceThreshold())
	{
		TraceResult.State = FObjectPositioningTraceResult::HitSuccess;
		TraceResult.HitObject = nullptr; // Unfortunately we don't know the hit object
		TraceResult.Location = HitLocation;
		TraceResult.SurfaceNormal = FVector::ZAxisVector; // Also don't have a normal to use (without doing multiple samples)
		return true;
	}

	return false;
}

bool UE::Positioning::MoveSelectionToCursor(
	FEditorViewportClient& InViewportClient,
	const UTypedElementSelectionSet& InSelectionSet,
	const FMoveSelectionToCursorParams& InParams)
{
	FViewport* Viewport = InViewportClient.Viewport;
	FEditorModeTools* ModeTools = InViewportClient.GetModeTools();
	UWorld* World = InViewportClient.GetWorld();
	if (!Viewport || !ModeTools || !World)
	{
		return false;
	}

	const FTypedElementListRef ElementsToMove = UEditorElementSubsystem::GetEditorManipulableElements(
		UEditorElementSubsystem::GetEditorNormalizedSelectionSet(InSelectionSet), UE::Widget::WM_Translate, World);
	if (ElementsToMove->Num() == 0)
	{
		return false;
	}

	FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
		Viewport,
		InViewportClient.GetScene(),
		InViewportClient.EngineShowFlags)
		.SetRealtimeUpdate(InViewportClient.IsRealtime()));
	const FSceneView* View = InViewportClient.CalcSceneView(&ViewFamily);
	if (!View)
	{
		return false;
	}

	const FViewportCursorLocation Cursor(View, &InViewportClient, Viewport->GetMouseX(), Viewport->GetMouseY());

	// Elements that don't move don't get ignored. This seems useful (e.g. so that if you lock terrain and
	//  selected everything in a region, you could still move along terrain).
	FCollisionQueryParams CollisionQueryParams;
	ElementsToMove->ForEachElement<ITypedElementWorldInterface>(
		[&CollisionQueryParams](const TTypedElement<ITypedElementWorldInterface>& InElement)
	{
		InElement.AddIgnoredElementToCollisionQueryParams(CollisionQueryParams, /*bAlsoIgnoreSubElements*/ true);
		return true;
	});

	FObjectPositioningTraceResult TraceResult = TraceWorldForPositionWithDefault(Cursor, *View, &CollisionQueryParams);

	TSharedPtr<FDepthCapture> DepthCapture;
	const bool bUsedDepthFallback = ConditionallyApplyDepthDropFallback(Cursor, *View, World,
		[&ElementsToMove](TSet<FPrimitiveComponentId>& OutPrimitiveIds)
		{
			ElementsToMove->ForEachElement<ITypedElementWorldInterface>(
				[&OutPrimitiveIds](const TTypedElement<ITypedElementWorldInterface>& InElement)
				{
					InElement.GetPrimitiveIdsToIgnore(OutPrimitiveIds, /*bAlsoIgnoreSubElements*/ true);
					return true;
				});
		},
		DepthCapture, TraceResult);

	const bool bIsPerspective = View->IsPerspectiveProjection();

	// If we didn't get any hits (including the depth fallback), then consider intersecting with
	//  the ground plane before using default placement. Not done in ortho views, where the plane would
	//  only change the depth along the view axis, which the user can't see.
	bool bUsedGroundPlaneFallback = false;
	if (TraceResult.State == FObjectPositioningTraceResult::Default && InParams.GroundPlaneZ.IsSet() && bIsPerspective)
	{
		const FVector RayOrigin = Cursor.GetOrigin();
		const FVector RayDirection = Cursor.GetDirection();
		if (!FMath::IsNearlyZero(RayDirection.Z))
		{
			const double DistanceAlongRay = (InParams.GroundPlaneZ.GetValue() - RayOrigin.Z) / RayDirection.Z;

			// The cap keeps rays near the horizon from sending the selection out of the world.
			if (DistanceAlongRay > 0.0 && DistanceAlongRay <= HALF_WORLD_MAX)
			{
				TraceResult.State = FObjectPositioningTraceResult::HitSuccess;
				TraceResult.Location = RayOrigin + RayDirection * DistanceAlongRay;
				TraceResult.SurfaceNormal = FVector::UpVector;
				TraceResult.HitObject = nullptr;
				bUsedGroundPlaneFallback = true;
			}
		}
	}

	const FVector PivotLocation = ModeTools->PivotLocation;
	if (TraceResult.State == FObjectPositioningTraceResult::Default && !bIsPerspective)
	{
		// If we failed to hit anything in ortho (and so we are using the default), we want to preserve
		//  the value along the collapsed axis rather than setting it to something arbitrary.
		switch (InViewportClient.GetViewportType())
		{
		case LVT_OrthoXY:
		case LVT_OrthoNegativeXY:
			TraceResult.Location.Z = PivotLocation.Z;
			break;
		case LVT_OrthoXZ:
		case LVT_OrthoNegativeXZ:
			TraceResult.Location.Y = PivotLocation.Y;
			break;
		case LVT_OrthoYZ:
		case LVT_OrthoNegativeYZ:
			TraceResult.Location.X = PivotLocation.X;
			break;
		default:
		{
			const FVector RayOrigin = Cursor.GetOrigin();
			const FVector RayDirection = Cursor.GetDirection();
			TraceResult.Location = RayOrigin + RayDirection * FVector::DotProduct(PivotLocation - RayOrigin, RayDirection);
			break;
		}
		}
	}

	if (TraceResult.State == FObjectPositioningTraceResult::Failed)
	{
		// Shouldn't really happen, since we use default
		return ensure(false);
	}

	const bool bHasSurfaceNormal = TraceResult.State == FObjectPositioningTraceResult::HitSuccess 
		&& !bUsedDepthFallback && !bUsedGroundPlaneFallback;
	FQuat DeltaRotation = FQuat::Identity;
	if (InParams.bAlignToSurfaceNormal && bHasSurfaceNormal)
	{
		const FQuat GizmoRotation = ModeTools->GetLocalCoordinateSystem().ToQuat();
		// TODO: This helper isn't actually actor specific, so it should get moved into ObjectPositioning
		DeltaRotation = FindActorAlignmentRotation(GizmoRotation, FVector::UpVector, TraceResult.SurfaceNormal) * GizmoRotation.Inverse();
	}

	const FVector TargetLocation = TraceResult.Location;

	// Perform the actual move
	bool bAnyMoved = false;
	ElementsToMove->ForEachElement<ITypedElementWorldInterface>(
		[&PivotLocation, &TargetLocation, &DeltaRotation, &bAnyMoved](const TTypedElement<ITypedElementWorldInterface>& InElement)
	{
		FTransform ElementTransform;
		if (InElement.GetWorldTransform(ElementTransform))
		{
			FVector OffsetFromGizmo = ElementTransform.GetLocation() - PivotLocation;
			OffsetFromGizmo = DeltaRotation.RotateVector(OffsetFromGizmo);
			ElementTransform.SetLocation(TargetLocation + OffsetFromGizmo);

			ElementTransform.SetRotation(DeltaRotation * ElementTransform.GetRotation());

			InElement.NotifyMovementStarted();
			bAnyMoved |= InElement.SetWorldTransform(ElementTransform);
			InElement.NotifyMovementEnded();
		}
		return true;
	});

	if (!bAnyMoved)
	{
		return false;
	}

	ModeTools->SetPivotLocation(TargetLocation, /*bIncGridBase*/ false);
	InViewportClient.Invalidate();

	return true;
}