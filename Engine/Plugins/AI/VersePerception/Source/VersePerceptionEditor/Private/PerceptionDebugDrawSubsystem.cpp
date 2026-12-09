// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionDebugDrawSubsystem.h"

#include "Component.h"
#include "Editor.h"
#include "Engine/World.h"
#include "LevelEditorViewport.h"
#include "PrimitiveSceneProxy.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "ShowFlags.h"
#include "SightPerceptionComponents.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PerceptionDebugDrawSubsystem)

namespace UE::VersePerception::Editor::PerceptionDebugDrawLocals
{
	/** Components are re-collected at this period; their transforms and values are read every frame. */
	constexpr double RefreshIntervalSeconds = 0.5;

	/** Draws a perception snapshot through the PDI, culling each shape against the view frustum. */
	class FPerceptionDebugSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		/** Copies the snapshot and computes each shape's world bounds. */
		FPerceptionDebugSceneProxy(const UPrimitiveComponent& InComponent, const TArray<FSightConeDrawData>& InCones, const TArray<FVolumeDrawData>& InVolumes,
			const TArray<FLineDrawData>& InLines, const TArray<FMarkerDrawData>& InMarkers, bool bInIgnoreShowFlag)
			: FPrimitiveSceneProxy(&InComponent)
			, Cones(InCones)
			, Volumes(InVolumes)
			, Lines(InLines)
			, Markers(InMarkers)
			, bIgnoreShowFlag(bInIgnoreShowFlag)
		{
			bWillEverBeLit = false;

			ConeBounds.Reserve(Cones.Num());
			for (const FSightConeDrawData& Cone : Cones)
			{
				ConeBounds.Add(CalcSightConeBounds(Cone));
			}

			VolumeBounds.Reserve(Volumes.Num());
			for (const FVolumeDrawData& Volume : Volumes)
			{
				VolumeBounds.Add(CalcVolumeBounds(Volume));
			}
		}

		//~ Begin FPrimitiveSceneProxy Interface
		virtual SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if ((VisibilityMap & (1 << ViewIndex)) == 0)
				{
					continue;
				}

				const FConvexVolume& Frustum = Views[ViewIndex]->ViewFrustum;
				FPrimitiveDrawInterface& PDI = *Collector.GetPDI(ViewIndex);
				for (int32 Index = 0; Index < Cones.Num(); ++Index)
				{
					if (IsInFrustum(Frustum, ConeBounds[Index]))
					{
						DrawSightCone(PDI, Cones[Index]);
					}
				}
				for (int32 Index = 0; Index < Volumes.Num(); ++Index)
				{
					if (IsInFrustum(Frustum, VolumeBounds[Index]))
					{
						DrawVolume(PDI, Volumes[Index]);
					}
				}
				for (const FLineDrawData& Line : Lines)
				{
					DrawLine(PDI, Line);
				}
				for (const FMarkerDrawData& Marker : Markers)
				{
					DrawMarker(PDI, Marker);
				}
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			const bool bShown = bIgnoreShowFlag || IsPerceptionShowFlagEnabled(View->Family->EngineShowFlags);

			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = bShown;
			Result.bDynamicRelevance = true;
			Result.bNormalTranslucency = bShown;
			Result.bSeparateTranslucency = bShown;
			return Result;
		}

		virtual uint32 GetMemoryFootprint() const override
		{
			return sizeof(*this) + GetAllocatedSize() + Cones.GetAllocatedSize() + Volumes.GetAllocatedSize() + Lines.GetAllocatedSize() + Markers.GetAllocatedSize()
				+ ConeBounds.GetAllocatedSize() + VolumeBounds.GetAllocatedSize();
		}
		//~ End FPrimitiveSceneProxy Interface

	private:
		/** Whether valid Bounds intersect Frustum. */
		static bool IsInFrustum(const FConvexVolume& Frustum, const FBox& Bounds)
		{
			return Bounds.IsValid && Frustum.IntersectBox(Bounds.GetCenter(), Bounds.GetExtent());
		}

		/** Sight cones to draw. */
		const TArray<FSightConeDrawData> Cones;

		/** Spatial volumes to draw. */
		const TArray<FVolumeDrawData> Volumes;

		/** Line segments to draw. */
		const TArray<FLineDrawData> Lines;

		/** Point markers to draw. */
		const TArray<FMarkerDrawData> Markers;

		/** Whether views draw this proxy regardless of the Perception show flag. */
		const bool bIgnoreShowFlag;

		/** World bounds of each entry in Cones, by index. */
		TArray<FBox> ConeBounds;

		/** World bounds of each entry in Volumes, by index. */
		TArray<FBox> VolumeBounds;
	};
}

UPerceptionDebugDrawComponent::UPerceptionDebugDrawComponent()
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	CastShadow = false;
	bSelectable = false;
	bIsEditorOnly = true;
}

bool UPerceptionDebugDrawComponent::SetDrawData(TArray<UE::VersePerception::Editor::FSightConeDrawData>&& InCones, TArray<UE::VersePerception::Editor::FVolumeDrawData>&& InVolumes,
	TArray<UE::VersePerception::Editor::FLineDrawData>&& InLines, TArray<UE::VersePerception::Editor::FMarkerDrawData>&& InMarkers)
{
	using namespace UE::VersePerception::Editor;

	if (Cones == InCones && Volumes == InVolumes && Lines == InLines && Markers == InMarkers)
	{
		return false;
	}

	Cones = MoveTemp(InCones);
	Volumes = MoveTemp(InVolumes);
	Lines = MoveTemp(InLines);
	Markers = MoveTemp(InMarkers);

	DrawBounds = FBox(ForceInit);
	for (const FSightConeDrawData& Cone : Cones)
	{
		DrawBounds += CalcSightConeBounds(Cone);
	}
	for (const FVolumeDrawData& Volume : Volumes)
	{
		DrawBounds += CalcVolumeBounds(Volume);
	}
	for (const FLineDrawData& Line : Lines)
	{
		DrawBounds += Line.Start;
		DrawBounds += Line.End;
	}
	for (const FMarkerDrawData& Marker : Markers)
	{
		DrawBounds += FBox::BuildAABB(Marker.Location, FVector(FMath::Max(Marker.Size, Marker.RingRadius)));
	}

	UpdateBounds();
	MarkRenderStateDirty();
	return true;
}

void UPerceptionDebugDrawComponent::SetIgnoreShowFlag(bool bInIgnoreShowFlag)
{
	if (bIgnoreShowFlag != bInIgnoreShowFlag)
	{
		bIgnoreShowFlag = bInIgnoreShowFlag;
		MarkRenderStateDirty();
	}
}

FPrimitiveSceneProxy* UPerceptionDebugDrawComponent::CreateSceneProxy()
{
	using namespace UE::VersePerception::Editor::PerceptionDebugDrawLocals;

	if (Cones.IsEmpty() && Volumes.IsEmpty() && Lines.IsEmpty() && Markers.IsEmpty())
	{
		return nullptr;
	}

	return new FPerceptionDebugSceneProxy(*this, Cones, Volumes, Lines, Markers, bIgnoreShowFlag);
}

FBoxSphereBounds UPerceptionDebugDrawComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return DrawBounds.IsValid ? FBoxSphereBounds(DrawBounds) : FBoxSphereBounds(FVector::ZeroVector, FVector::ZeroVector, 0.0);
}

bool UPerceptionDebugDrawSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World != nullptr
		&& World->WorldType == EWorldType::Editor
		&& Super::ShouldCreateSubsystem(Outer);
}

void UPerceptionDebugDrawSubsystem::Deinitialize()
{
	if (DrawComponent != nullptr && DrawComponent->IsRegistered())
	{
		DrawComponent->UnregisterComponent();
	}
	DrawComponent = nullptr;
	Detectors.Reset();
	SpatialParticipants.Reset();

	Super::Deinitialize();
}

void UPerceptionDebugDrawSubsystem::Tick(float DeltaTime)
{
	using namespace UE::VersePerception::Editor;
	using namespace UE::VersePerception::Editor::PerceptionDebugDrawLocals;

	Super::Tick(DeltaTime);

	const TArray<FLevelEditorViewportClient*> Viewports = bSuspended ? TArray<FLevelEditorViewportClient*>() : GetPerceptionViewports();
	if (Viewports.IsEmpty())
	{
		if (bWasShown && DrawComponent != nullptr)
		{
			DrawComponent->SetDrawData({}, {});
		}
		bWasShown = false;
		return;
	}
	bWasShown = true;

	const double Now = FPlatformTime::Seconds();
	if (Now >= NextRefreshTime)
	{
		RefreshTrackedComponents();
		NextRefreshTime = Now + RefreshIntervalSeconds;
	}

	TArray<FSightConeDrawData> Cones;
	for (const TWeakObjectPtr<verse::sight_detector_component>& WeakDetector : Detectors)
	{
		FSightConeDrawData Cone;
		if (const verse::sight_detector_component* Detector = WeakDetector.Get(); Detector != nullptr && TryMakeSightConeDrawData(*Detector, Cone))
		{
			Cones.Add(MoveTemp(Cone));
		}
	}

	TArray<FVolumeDrawData> Volumes;
	for (const TWeakObjectPtr<verse::component>& WeakParticipant : SpatialParticipants)
	{
		FVolumeDrawData Volume;
		if (const verse::component* Participant = WeakParticipant.Get(); Participant != nullptr && TryMakeVolumeDrawData(*Participant, Volume))
		{
			Volumes.Add(MoveTemp(Volume));
		}
	}

	if (GetOrCreateDrawComponent().SetDrawData(MoveTemp(Cones), MoveTemp(Volumes)))
	{
		for (FLevelEditorViewportClient* ViewportClient : Viewports)
		{
			ViewportClient->Invalidate(false, false);
		}
	}
}

TStatId UPerceptionDebugDrawSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPerceptionDebugDrawSubsystem, STATGROUP_Tickables);
}

void UPerceptionDebugDrawSubsystem::SetSuspended(bool bInSuspended)
{
	bSuspended = bInSuspended;
}

TArray<FLevelEditorViewportClient*> UPerceptionDebugDrawSubsystem::GetPerceptionViewports() const
{
	TArray<FLevelEditorViewportClient*> Viewports;
	if (GEditor == nullptr)
	{
		return Viewports;
	}

	const UWorld* World = GetWorld();
	for (FLevelEditorViewportClient* ViewportClient : GEditor->GetLevelViewportClients())
	{
		if (ViewportClient == nullptr || ViewportClient->GetWorld() != World)
		{
			continue;
		}

		FEngineShowFlags RenderedShowFlags = ViewportClient->EngineShowFlags;
		EngineShowFlagOverride(ESFIM_Editor, ViewportClient->GetViewMode(), RenderedShowFlags, false);
		if (UE::VersePerception::Editor::IsPerceptionShowFlagEnabled(RenderedShowFlags))
		{
			Viewports.Add(ViewportClient);
		}
	}
	return Viewports;
}

void UPerceptionDebugDrawSubsystem::RefreshTrackedComponents()
{
	Detectors.Reset();
	SpatialParticipants.Reset();

	const UWorld* World = GetWorld();
	TMap<const UClass*, bool> SpatialClassCache;
	ForEachObjectOfClass(verse::component::StaticClass(), [this, World, &SpatialClassCache](UObject* Object)
	{
		verse::component* Component = static_cast<verse::component*>(Object);
		if (Component->IsTemplate() || Component->GetWorld() != World || !Component->IsInEntity())
		{
			return;
		}

		if (verse::sight_detector_component* Detector = Cast<verse::sight_detector_component>(Component))
		{
			Detectors.Add(Detector);
		}

		const UClass* Class = Component->GetClass();
		bool* bIsSpatial = SpatialClassCache.Find(Class);
		if (bIsSpatial == nullptr)
		{
			bIsSpatial = &SpatialClassCache.Add(Class, UE::VersePerception::Editor::IsSpatialParticipant(*Component));
		}
		if (*bIsSpatial)
		{
			SpatialParticipants.Add(Component);
		}
	});
}

UPerceptionDebugDrawComponent& UPerceptionDebugDrawSubsystem::GetOrCreateDrawComponent()
{
	if (DrawComponent == nullptr)
	{
		DrawComponent = NewObject<UPerceptionDebugDrawComponent>(this, NAME_None, RF_Transient);
	}

	if (!DrawComponent->IsRegistered())
	{
		DrawComponent->RegisterComponentWithWorld(GetWorld());
	}

	return *DrawComponent;
}
