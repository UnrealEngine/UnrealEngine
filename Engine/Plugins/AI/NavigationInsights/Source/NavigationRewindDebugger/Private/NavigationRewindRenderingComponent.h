// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/PrimitiveComponent.h"
#include "Containers/Map.h"
#include "DebugRenderSceneProxy.h"
#include "Math/Color.h"
#include "Math/Box2D.h"
#include "NavMesh/NavMeshRenderingComponent.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationStateModel.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "NavigationRewindRenderingComponent.generated.h"

class FRenderTarget;
class UNavigationRewindSettings;
struct FNavigationPathfindingDrawData;
struct FNavigationPathfindingTarget;

namespace UE::Navigation::Rewind
{
	// The engine navmesh renderer keeps its colors private to its translation unit.
	inline constexpr FColor RecastMeshColor(140, 255, 0, 164);
	inline constexpr FColor RebuiltTileColor(255, 0, 0, 64);
	inline constexpr FColor QueuedTileColor(255, 160, 32);
	inline constexpr FColor RunningTileColor(64, 160, 255);
}

/** Bounded, explicitly armed callback markers for this editor module. */
class FNavigationRewindCallbackScope
{
public:
	enum class ECallback
	{
		ExtensionUpdate,
		AnalysisSessionOpened,
		AnalysisSessionClosed,
		ExtensionClear,
		ModuleShutdown,
		ViewportTick,
		RenderingSetState,
		RenderingCreateSceneProxy,
		RenderingCreateRenderState,
		RenderingDestroyRenderState,
		ControllerInitialize,
		ControllerTick,
		ControllerStatus,
		ControllerRefresh,
		ControllerReset,
		ControllerShutdown,
		Count
	};

	explicit FNavigationRewindCallbackScope(ECallback Callback);
	~FNavigationRewindCallbackScope();
	FNavigationRewindCallbackScope(const FNavigationRewindCallbackScope&) = delete;
	FNavigationRewindCallbackScope& operator=(const FNavigationRewindCallbackScope&) = delete;
	static void SetSampleLimit(int32 SampleLimit);

private:
	const TCHAR* Name = nullptr;
	uint64 Invocation = 0;
	uint32 Generation = 0;
	int32 Sample = 0;
	bool bLog = false;
};

/** Camera-centered distance that limits what the plugin draws and hit-tests. */
struct FNavigationDrawRange
{
	FVector Camera = FVector::ZeroVector;
	/** Distance in centimeters; zero or less means unlimited. */
	double Distance = 0.;

	bool IsLimited() const
	{
		return Distance > 0.;
	}

	bool Contains(const FVector& Point) const;
	bool Contains(const FBox& Box) const;
	bool ContainsSegment(const FVector& Start, const FVector& End) const;
	/**
	 * True when the drawing shows this tile, with its polygons and links. Drawing and picking both call it, so
	 * everything drawn can be picked. Recorded tiles use their fitted polygon bounds; a tile without bounds is not drawn.
	 */
	bool ContainsTile(const FNavigationCursorMesh& Mesh, const FNavigationTileKey& Key, const FNavigationCursorTile& Tile,
		const FVector& Offset) const;
	/** The NavigationRewind.DrawDistanceMeters value in centimeters. */
	static double GetConfiguredDistance();
	/** Camera cell in the XY plane, used to rebuild the drawing only when the camera moves to another cell. */
	static FIntPoint GetCameraCell(const FVector& Camera, double CellSize);
	/**
	 * The cell size of the drawing in centimeters: the recorded tile size, at least 1000. A bigger cell rebuilds the
	 * drawing less often while the camera flies, at the cost of drawing a slightly wider range.
	 */
	static double GetCellSize(double TileSize);
	/**
	 * The range the drawing covers while the camera stays in its cell: centered on the cell and half a cell diagonal wider.
	 * Picking uses the same range, so everything drawn can be picked. Unlimited when the distance is zero or less.
	 */
	static FNavigationDrawRange FromCamera(const FVector& CameraLocation, double CellSize, double ConfiguredDistance);
};

/** A pathfind label as the canvas placed it, in viewport pixels. */
struct FNavigationPlacedLabel
{
	FBox2D PixelBounds = FBox2D(ForceInit);
	FNavigationPathfindingTarget Target;
};

/** Draws colored labels in every view; engine navmesh labels are white and need the Navigation show flag. */
class FNavigationRewindLabelHelper : public FDebugDrawDelegateHelper
{
public:
	TArray<FDebugRenderSceneProxy::FText3d> Labels;
	/** Labels that select a pathfind item when clicked: the label index and the item it names. */
	TArray<TPair<int32, FNavigationPathfindingTarget>> LabelTargets;
	/** The pathfind labels the last canvas draw into Viewport placed, with the size of that canvas in pixels. */
	static const TArray<FNavigationPlacedLabel>& GetPlacedLabels(const FRenderTarget* Viewport, FIntPoint& OutViewSize);
	/** Replaces the pathfind labels placed in Viewport by its latest canvas draw. */
	static void SetPlacedLabels(const FRenderTarget* Viewport, FIntPoint ViewSize,
		TArray<FNavigationPlacedLabel>&& PlacedLabels);
	/**
	 * The viewport a debug draw canvas draws into. Editor viewports draw debug text into a separate debug canvas, so its
	 * render target is not the viewport that receives the clicks; the view family names that viewport.
	 */
	static const FRenderTarget* GetLabelViewport(const UCanvas& Canvas);
	/** The target of the label under a viewport pixel, or false. Later labels draw on top of earlier ones. */
	static bool FindLabelAt(const TArray<FNavigationPlacedLabel>& PlacedLabels, const FVector2D& Pixel,
		FNavigationPathfindingTarget& OutTarget);
	TArray<FNavigationPathfindingDrawPoint> PathfindingMarkers;
	TArray<FNavigationPathfindingDrawLine> PathfindingDashedLines;
	int32 FirstPathfindingLabel = 0;
	/** Indices of labels drawn at SmallLabelScale, such as the recording area labels. */
	TArray<int32> SmallLabels;
	static constexpr float SmallLabelScale = 0.8f;

	/** Appends game-thread canvas callback diagnostics to the rendering state dump. */
	void AppendCanvasDiagnostics(TArray<FString>& OutLines) const;

	/** Pixel bounds shared by marker drawing and headless geometry checks. */
	static FBox2D GetMarkerBounds(const FVector2D& Center, double HalfSize);
	/** Converts viewport-pixel marker dimensions to the scaled canvas coordinates. */
	static double GetCanvasMarkerSize(double PixelSize, double DPIScale);
	/** Clips projected dash endpoints before iteration, bounding work by the viewport size. */
	static bool ClipDashedLine(FVector2D& Start, FVector2D& End, const FVector2D& ViewportSize);
	/** Clips world endpoints against signed distances to the view's near plane before projection. */
	static bool ClipDashedLineDepth(FVector& Start, FVector& End, double StartDepth, double EndDepth);
	/** Places a label inside the viewport, avoiding the padded rectangles already used. */
	static FBox2D PlaceLabel(const FVector2D& Anchor, const FVector2D& Size,
		const FVector2D& ViewportSize, const TArray<FBox2D>& Occupied);

protected:
	virtual void RegisterDebugDrawDelegateInternal() override;
	virtual void DrawDebugLabels(UCanvas* Canvas, APlayerController* PlayerController) override;

private:
	void HandleRewindDebugLabels(UCanvas* Canvas, APlayerController* PlayerController);
	uint64 CanvasCallbackCount = 0;
	uint64 CanvasDrawCount = 0;
	int32 VisibleMarkerCount = 0;
	int32 VisibleLabelCount = 0;
};

/** Transient cursor geometry owned by the Navigation Rewind extension, drawn by the engine navmesh renderer. */
UCLASS(Transient)
class UNavigationRewindRenderingComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UNavigationRewindRenderingComponent();
	void SetState(const FNavigationCursorState& State, uint64 NavDataId,
		const TArray<uint64>& WorldMeshes, const UNavigationRewindSettings& Settings,
		const FString& SelectedSource = FString(), const FNavigationLinkKey& HoveredLink = FNavigationLinkKey(),
		const FNavigationPolygonKey& HoveredPolygon = FNavigationPolygonKey(), bool bHoverPinned = false,
		const FNavigationPolygonKey& PointerPolygon = FNavigationPolygonKey(), const FNavigationLinkKey& PointerLink = FNavigationLinkKey(),
		const UE::Navigation::FPathfindingRecord* PathfindingQuery = nullptr,
		const FNavigationPathfindingDrawData* PathfindingDrawData = nullptr,
		const FNavigationPathfindingTarget* PathfindingTarget = nullptr,
		const FNavigationPathfindingDrawData* PreviewDrawData = nullptr,
		const FNavigationPathfindingTarget* HoverTarget = nullptr,
		const FNavigationDrawRange& DrawRange = FNavigationDrawRange(), bool bHighlightsOnly = false);
	/**
	 * Turns the canvas labels of this component off. The hover drawing uses a second component without labels, because
	 * label placement for picking is shared by every component.
	 */
	void SetDrawsLabels(bool bInDrawsLabels)
	{
		bDrawsLabels = bInDrawsLabels;
	}
	/**
	 * Names the recorded data the next SetState draws, as the session generation and the state revision. With it, the
	 * connections of a pinned polygon are found once per selection and recorded data; finding them scans every
	 * recorded tile. Without it they are found on every SetState.
	 */
	void SetStateIdentity(uint64 InSessionGeneration, uint64 InStateRevision)
	{
		StateIdentity = {InSessionGeneration, InStateRevision};
		bHasStateIdentity = true;
	}
	/** Samples CPU window eligibility on demand without updating the rendered state. */
	void CollectDiagnostics(const FNavigationCursorState& State, uint64 NavDataId,
		const TArray<uint64>& WorldMeshes, const UNavigationRewindSettings& Settings,
		bool bDiagnosticsEnabled, TArray<FString>& OutLines) const;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	const FNavMeshSceneProxyData& GetProxyData() const
	{
		return ProxyData;
	}
	const TArray<FDebugRenderSceneProxy::FText3d>& GetLabels() const
	{
		return LabelHelper.Labels;
	}
	/** Pathfind geometry uses the general debug proxy, without the navmesh distance cutoff. */
	const TArray<FDebugRenderSceneProxy::FDebugLine>& GetPathfindingLines() const
	{
		return PathfindingLines;
	}
	const TArray<FDebugRenderSceneProxy::FMesh>& GetPathfindingMeshes() const
	{
		return PathfindingMeshes;
	}
	const TArray<FNavigationPathfindingDrawPoint>& GetPathfindingMarkers() const
	{
		return LabelHelper.PathfindingMarkers;
	}
	uint8 GetDrawAlpha() const
	{
		return DrawAlpha;
	}
	int32 GetViewerWindowCount() const
	{
		return ViewerWindowCount;
	}

	/** Offset the engine draws this mesh with: the draw offset plus a tenth of the agent radius, unless the offset is zero. */
	static FVector GetDrawOffset(const FNavigationCursorMesh& Mesh, double DrawZOffset);
	/** Appends the 8-segment arc the engine draws for a segment link edge, from Start to End shifted by Offset. */
	static void GatherArc(const FVector& Start, const FVector& End, const FVector& Offset,
		TArray<FDebugRenderSceneProxy::FDebugLine>& OutLines);
	/** Appends the lines the engine draws for one link to OutData.NavLinkLines, at OutData.NavMeshDrawOffset. */
	static void GatherLinkLines(const FNavigationCursorMesh& Mesh, const FNavigationRecordedLink& Link,
		FNavMeshSceneProxyData& OutData);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNavigationPathfindGapRenderingTest;
#endif
	virtual void CreateRenderState_Concurrent(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState_Concurrent() override;
	FNavMeshSceneProxyData ProxyData;
	TMap<FString, TWeakObjectPtr<UClass>> AreaClassCache;
	TArray<FDebugRenderSceneProxy::FDebugLine> PathfindingLines;
	TArray<FDebugRenderSceneProxy::FMesh> PathfindingMeshes;
	FNavigationRewindLabelHelper LabelHelper;
	FBox RecordedBounds = FBox(ForceInit);
	uint8 DrawAlpha = 64;
	bool bDrawsLabels = true;
	/** Session generation and state revision from SetStateIdentity. */
	TPair<uint64, uint64> StateIdentity = {0, 0};
	bool bHasStateIdentity = false;
	/** The pinned polygon's connections and the polygon, time and state identity they were found for. */
	TArray<FNavigationConnection> PinnedConnections;
	FNavigationPolygonKey PinnedConnectionsPolygon;
	double PinnedConnectionsTime = -DBL_MAX;
	TPair<uint64, uint64> PinnedConnectionsIdentity = {0, 0};
	int32 ViewerWindowCount = 0;
	/** Tiles drawn by the last SetState, read back by diagnostics. */
	int32 PolygonTileCount = 0;
	int32 RunningTintedTileCount = 0;
	int32 RunningPolygonOutlineCount = 0;
	int32 RunningBoundsOutlineCount = 0;
};
