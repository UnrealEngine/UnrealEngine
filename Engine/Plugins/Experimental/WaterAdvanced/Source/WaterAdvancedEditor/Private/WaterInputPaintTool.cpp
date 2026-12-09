// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterInputPaintTool.h"

#include "WaterAdvancedEditorModule.h" // LogWaterAdvancedEditor
#include "ShallowWaterRiverActor.h"
#include "InteractiveToolManager.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"
#include "Engine/EngineTypes.h"
#include "Engine/HitResult.h"
#include "CollisionQueryParams.h"
#include "WaterBodyActor.h"
#include "WaterBodyComponent.h"

namespace
{
	UShallowWaterRiverComponent* FindSelectedRiverComponent(const FToolBuilderState& SceneState)
	{
		for (AActor* Actor : SceneState.SelectedActors)
		{
			if (Actor)
			{
				if (UShallowWaterRiverComponent* Comp = Actor->FindComponentByClass<UShallowWaterRiverComponent>())
				{
					return Comp;
				}
			}
		}
		return nullptr;
	}
}

// --- Builder ---

bool UWaterInputPaintToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return FindSelectedRiverComponent(SceneState) != nullptr;
}

UInteractiveTool* UWaterInputPaintToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UWaterInputPaintTool* Tool = NewObject<UWaterInputPaintTool>(SceneState.ToolManager);
	Tool->SetTargetComponent(FindSelectedRiverComponent(SceneState));
	Tool->SetWorld(SceneState.World); // UMeshSurfacePointTool TargetWorld (HitTest uses the component's world directly)
	return Tool;
}

// --- Properties (button forwarders) ---

void UWaterInputPaintToolProperties::ClearActiveChannel()
{
	if (OwningTool.IsValid())
	{
		OwningTool->ClearActiveChannel();
	}
}

// --- Tool ---

void UWaterInputPaintTool::Setup()
{
	// UBaseBrushTool::Setup creates BrushProperties, the brush-stamp indicator gizmo, the brush-adjust
	// behaviors, and (via UMeshSurfacePointTool) the click-drag + hover behaviors with Shift/Ctrl modifiers.
	UBaseBrushTool::Setup();

	// Brush radius/strength persist across paint sessions via the property-set cache (saved in Shutdown). Apply
	// the first-run defaults, then RestoreProperties so a previously-saved radius/strength wins. Use a
	// tool-specific cache id - UBrushBaseProperties is shared by other editor brush tools, so the default id
	// would cross-pollute their settings with ours. Re-assert the structural flags AFTER restore so they always
	// win: explicit world-cm radius mode (vs dimension-relative sizing), and hide the inherited 0-1 Falloff
	// slider in favour of our own unbounded FalloffExponent (UWaterInputPaintToolProperties).
	if (BrushProperties)
	{
		BrushProperties->BrushRadius = 200.0f;
		BrushProperties->BrushStrength = 1.0f;
		BrushProperties->RestoreProperties(this, TEXT("WaterInputPaint"));
		BrushProperties->bSpecifyRadius = true;
		BrushProperties->bShowFalloff = false;
		RecalculateBrushRadius();
	}

	Properties = NewObject<UWaterInputPaintToolProperties>(this);
	Properties->OwningTool = this;
	AddToolPropertySource(Properties);
	Properties->RestoreProperties(this, TEXT("WaterInputPaint")); // restore Channel + FalloffExponent

	if (UShallowWaterRiverComponent* Comp = TargetComponent.Get())
	{
		// Make sure the river has a surface to trace against before painting starts. Editor
		// reregisters (e.g. a Render State edit) and PIE round-trips tear down the heightfield
		// collision the brush relies on without rebuilding it, which otherwise leaves the tool
		// active but unable to hit the water (every click falls through to camera navigation).
		Comp->EnsureInputPaintCollision();

		if (!Comp->EnsureInputPaintCanvases())
		{
			UE_LOGF(LogWaterAdvancedEditor, Warning, "Failed to allocate paint canvases for %ls (no valid water bodies?)", *Comp->GetName());
		}

		// Swap the water bodies to the live preview material for the starting channel.
		LastPreviewChannel = Properties->Channel;
		Comp->BeginInputPaintPreview(LastPreviewChannel);
	}
	else
	{
		UE_LOGF(LogWaterAdvancedEditor, Warning, "Tool Setup with no target component (is a ShallowWaterRiver selected?)");
	}
}

void UWaterInputPaintTool::OnTick(float DeltaTime)
{
	UBaseBrushTool::OnTick(DeltaTime);

	// Push channel changes from the property panel to the live preview (cheap; no-op if unchanged).
	if (Properties && Properties->Channel != LastPreviewChannel)
	{
		LastPreviewChannel = Properties->Channel;
		if (UShallowWaterRiverComponent* Comp = TargetComponent.Get())
		{
			Comp->SetInputPaintPreviewChannel(LastPreviewChannel);
		}
	}
}

void UWaterInputPaintTool::Shutdown(EToolShutdownType ShutdownType)
{
	// Restore the water bodies' original materials, then persist whatever was painted this session.
	if (UShallowWaterRiverComponent* Comp = TargetComponent.Get())
	{
		Comp->EndInputPaintPreview();
		Comp->BakeInputPaintTextures();
	}

	// Persist brush radius/strength + channel/falloff so they carry across re-entering paint mode (same
	// tool-specific cache id RestoreProperties reads in Setup).
	if (BrushProperties)
	{
		BrushProperties->SaveProperties(this, TEXT("WaterInputPaint"));
	}
	if (Properties)
	{
		Properties->SaveProperties(this, TEXT("WaterInputPaint"));
	}

	// Base teardown destroys the brush-stamp indicator gizmo.
	UBaseBrushTool::Shutdown(ShutdownType);
}

double UWaterInputPaintTool::EstimateMaximumTargetDimension()
{
	if (UShallowWaterRiverComponent* Comp = TargetComponent.Get())
	{
		FVector Origin;
		FVector2D WorldSize;
		FIntPoint Res;
		if (Comp->ComputeSimTransform(Origin, WorldSize, Res))
		{
			return FMath::Max(WorldSize.X, WorldSize.Y);
		}
	}
	return 10000.0;
}

bool UWaterInputPaintTool::TraceToWater(const FRay& Ray, FVector& OutWorldPoint) const
{
	UShallowWaterRiverComponent* Comp = TargetComponent.Get();
	if (!Comp)
	{
		return false;
	}

	UWorld* World = Comp->GetWorld();
	if (!World)
	{
		return false;
	}

	const FVector Start = Ray.Origin;
	const FVector Dir = Ray.Direction;
	const double TraceDist = 1.0e8; // ~1000 km: comfortably spans any river from any editor camera distance
	const FVector End = Start + Dir * TraceDist;

	// Trace by the water OBJECT channel rather than a trace channel. Both representations of the river
	// surface carry the water body's object type (FCC_Object_Water): the spline-mesh convexes restore it in
	// CopySharedCollisionSettingsToComponent, and the baked heightfield actor is built with it in
	// CreateHeightfieldPhysicsActor. So a single object-query hits whichever collision currently exists
	// (spline convex pre-bake, heightfield post-bake) across the bake<->preview<->render cycles, and -
	// because the landscape is WorldStatic, not the water object type - never punches through to it. The
	// water bodies' profile responds Overlap (not Block) to trace channels, which is exactly why a
	// LineTraceByChannel would fall through to the landscape and yield the camera-dependent XY offset.
	//
	// Channel selection: an explicit InputPaintTraceChannel override (anything other than the default
	// ECC_WorldStatic) is used directly, for projects that route water collision through a custom channel.
	// Otherwise we auto-detect from the water body's own object channel (FCC_Object_Water in Fortnite).
	ECollisionChannel WaterObjectType = Comp->InputPaintTraceChannel;
	if (WaterObjectType == ECC_WorldStatic)
	{
		for (const TSoftObjectPtr<AWaterBody>& CurrWaterBody : Comp->SourceRiverWaterBodies)
		{
			if (AWaterBody* WaterBodyActor = CurrWaterBody.Get())
			{
				if (UWaterBodyComponent* CurrWaterBodyComponent = WaterBodyActor->GetWaterBodyComponent())
				{
					WaterObjectType = CurrWaterBodyComponent->GetCollisionObjectType();
					break;
				}
			}
		}
	}

	FCollisionObjectQueryParams ObjectParams(WaterObjectType);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(WaterInputPaintTrace), /*bTraceComplex=*/true);
	FHitResult Hit;
	// IsPaintableWaterBody restricts the hit to THIS river's water bodies (not some other lake/ocean
	// sharing the water object channel) and acts as the water-only paint stencil.
	if (World->LineTraceSingleByObjectType(Hit, Start, End, ObjectParams, Params)
		&& Comp->IsPaintableWaterBody(Hit.GetActor()))
	{
		OutWorldPoint = Hit.ImpactPoint;
		return true;
	}
	return false;
}

bool UWaterInputPaintTool::ComputeCanvasUV(const FVector& WorldPoint, FVector2D& OutUV) const
{
	UShallowWaterRiverComponent* Comp = TargetComponent.Get();
	if (!Comp)
	{
		return false;
	}

	FVector Origin;
	FVector2D WorldSize;
	FIntPoint Res;
	if (!Comp->ComputeSimTransform(Origin, WorldSize, Res))
	{
		return false;
	}

	// Origin (SystemPos) is the CENTER of the region and WorldSize is the FULL size (the Niagara grid spans
	// center +/- WorldSize/2), so the +0.5 maps the centered region to [0,1] UV. Matches the material's
	// BakedWaterSimLocation/BakedWaterSimSize sampling convention.
	const FVector2D UV(
		(WorldPoint.X - Origin.X) / WorldSize.X + 0.5,
		(WorldPoint.Y - Origin.Y) / WorldSize.Y + 0.5);

	// Only paint within the sim region footprint.
	if (UV.X < 0.0 || UV.X > 1.0 || UV.Y < 0.0 || UV.Y > 1.0)
	{
		return false;
	}

	OutUV = UV;
	return true;
}

bool UWaterInputPaintTool::HitTest(const FRay& Ray, FHitResult& OutHit)
{
	FVector WorldPoint;
	if (!TraceToWater(Ray, WorldPoint))
	{
		return false;
	}

	FVector2D UV;
	if (!ComputeCanvasUV(WorldPoint, UV))
	{
		return false; // hit water but outside the paintable sim region
	}

	// Populate enough of the hit for the brush indicator (position + an up normal for the ring orientation).
	OutHit.bBlockingHit = true;
	OutHit.Location = WorldPoint;
	OutHit.ImpactPoint = WorldPoint;
	OutHit.Normal = FVector::UpVector;
	OutHit.ImpactNormal = FVector::UpVector;
	OutHit.Distance = static_cast<float>((WorldPoint - Ray.Origin).Size());
	return true;
}

void UWaterInputPaintTool::StampAtWorldPoint(const FVector& WorldPoint)
{
	UShallowWaterRiverComponent* Comp = TargetComponent.Get();
	if (!Comp || !Properties)
	{
		return;
	}

	FVector2D UV;
	if (!ComputeCanvasUV(WorldPoint, UV))
	{
		return; // outside the paintable sim region
	}

	FVector Origin;
	FVector2D WorldSize;
	FIntPoint Res;
	if (!Comp->ComputeSimTransform(Origin, WorldSize, Res))
	{
		return;
	}

	// World-cm brush radius -> per-axis UV radius keeps the stamp circular in world space on non-square grids.
	const double Radius = GetCurrentBrushRadius();
	const FVector2D RadiusUV(Radius / WorldSize.X, Radius / WorldSize.Y);
	// Shift = erase (inherited GetShiftToggle, latched at stroke start by the base click-drag behavior).
	Comp->StampInputPaint(Properties->Channel, UV, RadiusUV, BrushProperties->BrushStrength, Properties->FalloffExponent, GetShiftToggle());
}

void UWaterInputPaintTool::OnBeginDrag(const FRay& Ray)
{
	UBaseBrushTool::OnBeginDrag(Ray); // updates LastBrushStamp / indicator

	// Start a fresh stroke and seed the spacing tracker so OnUpdateDrag lays dabs at a constant world-distance
	// interval (drag-speed independent) instead of one per frame.
	bHasLastStampPoint = false;
	FVector WorldPoint;
	if (TraceToWater(Ray, WorldPoint))
	{
		StampAtWorldPoint(WorldPoint);
		LastStampWorldPoint = WorldPoint;
		bHasLastStampPoint = true;
	}
}

void UWaterInputPaintTool::OnUpdateDrag(const FRay& Ray)
{
	UBaseBrushTool::OnUpdateDrag(Ray); // updates LastBrushStamp / indicator

	FVector WorldPoint;
	if (!TraceToWater(Ray, WorldPoint))
	{
		// Off the water surface this frame. Forget the last dab so that when the cursor returns we re-seed
		// with a single dab rather than interpolating a line across the lifted gap (which would also make the
		// next stroke segment's distance - and thus the dab count below - unbounded).
		bHasLastStampPoint = false;
		return;
	}

	if (!bHasLastStampPoint)
	{
		// First valid hit of the stroke (e.g. drag began off-water): seed the tracker.
		StampAtWorldPoint(WorldPoint);
		LastStampWorldPoint = WorldPoint;
		bHasLastStampPoint = true;
		return;
	}

	// Walk from the last dab to the current hit in fixed world-distance steps, stamping at each. This makes a
	// slow drag and a fast drag deposit the same dab density along the path (and fills the gaps a fast drag
	// would otherwise leave between per-frame samples), so the brush falloff reads consistently.
	const double Spacing = FMath::Max(UE_KINDA_SMALL_NUMBER, BrushSpacingFraction * GetCurrentBrushRadius());
	const double Dist = FVector::Dist(LastStampWorldPoint, WorldPoint);
	if (Dist < Spacing)
	{
		return; // not far enough yet; the sub-spacing remainder carries into the next update
	}

	const FVector Dir = (WorldPoint - LastStampWorldPoint).GetSafeNormal();

	// Cap dabs per update: the brush radius clamps as low as 0.01cm (and tablet pressure scales it down
	// further), so without a bound a tiny radius or a large jump would issue a runaway number of canvas
	// draws in one frame and hang the editor. Excess distance beyond the cap is simply dropped.
	constexpr int32 MaxDabsPerUpdate = 256;
	const int32 NumDabs = FMath::Min(MaxDabsPerUpdate, FMath::FloorToInt32(Dist / Spacing));
	for (int32 DabIndex = 1; DabIndex <= NumDabs; ++DabIndex)
	{
		StampAtWorldPoint(LastStampWorldPoint + Dir * (Spacing * DabIndex));
	}
	// Advance to the last dab actually placed; the sub-spacing leftover carries into the next update.
	LastStampWorldPoint += Dir * (Spacing * NumDabs);
}

void UWaterInputPaintTool::ClearActiveChannel()
{
	if (UShallowWaterRiverComponent* Comp = TargetComponent.Get())
	{
		Comp->ClearInputPaintCanvas(Properties ? Properties->Channel : EWaterInputPaintChannel::Acceleration);
	}
}
