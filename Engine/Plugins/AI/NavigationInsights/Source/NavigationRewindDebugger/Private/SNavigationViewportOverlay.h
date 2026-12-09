// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Layout/Geometry.h"
#include "Math/IntRect.h"
#include "Math/Matrix.h"
#include "Math/Range.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "NavigationEventReadModel.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingDrawData.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationStateModel.h"
#include "Styling/SlateColor.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

class FViewport;
class IInputProcessor;
class SBox;
class SButton;
class SComboButton;
class SHorizontalBox;
class SImage;
class SLevelViewport;
class STextBlock;
class SVerticalBox;
class UWorld;
struct FHistoricalItemMetadata;

struct FNavigationHoverHit
{
	uint64 NavDataId = 0;
	FNavigationTileKey Tile;
	int32 PolygonIndex = INDEX_NONE;
	int32 LinkIndex = INDEX_NONE;
	double Distance = DBL_MAX;
};

/** World size of one screen pixel at a distance along the view ray: Constant + PerDistance * Distance. */
struct FNavigationHoverPixelScale
{
	double PerDistance = 0.;
	double Constant = 0.;

	double GetPixelSize(double Distance) const
	{
		return Constant + PerDistance * Distance;
	}
};

/** How a pick chose its link: the winner and the nearest other link within the tolerance, with their distances in pixels. */
struct FNavigationHoverPick
{
	FNavigationHoverHit Best;
	double BestPixels = DBL_MAX;
	FNavigationHoverHit RunnerUp;
	double RunnerUpPixels = DBL_MAX;
};

/** Viewport pixel the hover ray goes through. */
struct FNavigationHoverPointer
{
	FVector2D Position = FVector2D::ZeroVector;
	/** The game holds the mouse with the cursor hidden, so the ray goes through its crosshair. */
	bool bCrosshair = false;
};

/** Reuses geometry picking only while the complete projected view and recorded inputs match. */
struct FNavigationViewportPickCache
{
	struct FKey
	{
		uint64 Generation = 0;
		uint64 StateRevision = 0;
		uint64 PathfindingRevision = 0;
		uint64 SelectionRevision = 0;
		uint64 EligibleMeshesRevision = 0;
		uint64 WorldId = 0;
		uint64 NavDataId = 0;
		uint64 QueryId = 0;
		double Time = 0.;
		/** Non-zero while recording is live, where the recorded inputs are read at a fixed rate instead. */
		int64 LiveEpoch = 0;
		FVector Origin = FVector::ZeroVector;
		FVector Direction = FVector::ZeroVector;
		FMatrix ViewProjection = FMatrix::Identity;
		FIntRect ViewRect;
		FVector2D Pointer = FVector2D::ZeroVector;
		double PixelConstant = 0.;
		double PixelPerDistance = 0.;
		double Opacity = 0.;
		double ZOffset = 0.;
		double Hold = 0.;
		/** Draw distance in centimeters around the ray origin; zero is unlimited. */
		double DrawDistance = 0.;
		int32 Overlays = 0;
		bool bSelectedOnly = false;

		bool operator==(const FKey& Other) const = default;
	};

	struct FResult
	{
		FNavigationHoverHit Hit;
		FNavigationHoverPick Pick;
		FNavigationPathfindingHit PathfindingHit;
		TSharedPtr<const FNavigationPathfindingDrawData> PathfindingData;
		TSharedPtr<const FNavigationTilePolygons> Polygons;
	};

	const FResult* Find(const FKey& Key) const;
	void Store(const FKey& Key, FResult Result);

private:
	TOptional<FKey> CachedKey;
	FResult CachedResult;
};

/**
 * A section that starts collapsed. Its expanded state is plain widget data, never a bound attribute: Slate evaluates
 * bound visibility a frame after a widget is created, and a collapsed body would paint over the rows below it until then.
 */
class SNavigationDisclosure : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationDisclosure)
	{
	}
		SLATE_ARGUMENT(FText, Heading)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);
	bool IsExpanded() const;
	void SetExpanded(bool bExpanded);

private:
	TSharedPtr<SBox> Body;
	TSharedPtr<SImage> Arrow;
};

#if WITH_DEV_AUTOMATION_TESTS
/** Sets the shared card expansion for a scope without saving it, so a test never changes the user's saved choice. */
struct FNavigationScopedCardExpansion
{
	explicit FNavigationScopedCardExpansion(bool bExpanded);
	~FNavigationScopedCardExpansion();

private:
	bool bPrevious = false;
};
#endif

/** Show controls and inspection of recorded geometry in a level viewport. */
class SNavigationViewportOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationViewportOverlay)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
		SLATE_ARGUMENT(TSharedPtr<SLevelViewport>, Viewport)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);
	virtual ~SNavigationViewportOverlay() override;
	/** Releases viewport input and highlights before the overlay is removed. */
	void Deactivate();
	/** The camera position of the viewport's view, which limits what is drawn; false when the viewport has no view yet. */
	bool GetViewCameraLocation(FVector& OutLocation) const;
	/** Queries instantiated controls and their viewport ancestry only when requested. */
	void CollectDiagnostics(bool bDiagnosticsEnabled, TArray<FString>& OutLines) const;
	virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
	/**
	 * Picks the nearest polygon or tile under the ray, or a link the engine draws within 7 pixels of it. A link wins
	 * over the surface behind it when it is in front of it or less than 20 cm behind it.
	 */
	static FNavigationHoverHit HitTest(const FNavigationCursorState& State, const TArray<uint64>& NavDataIds,
		const FVector& Origin, const FVector& Direction, double ZOffset, int32 Overlays, double Hold,
		const FNavigationHoverPixelScale& PixelScale, FNavigationHoverPick* OutPick = nullptr,
		const FNavigationPathfindingPickView* PickView = nullptr, const FNavigationDrawRange& DrawRange = FNavigationDrawRange());
	/** The viewport center while the game captures the mouse and hides the cursor, otherwise the mouse. */
	static FNavigationHoverPointer GetHoverPointer(bool bMouseCaptured, bool bCursorVisible, const FIntPoint& ViewportSize,
		const FIntPoint& MousePosition);
	/** True while a pin gesture stays within the screen-space click tolerance. */
	static bool IsPinClick(const FVector2f& DownPosition, const FVector2f& Position);
	/** Card tabs in the order they show. */
	enum class ECardTab : uint8
	{
		Link, Polygon, Connections, Tile, Dirty, Issues, Pathfind, Endpoints, Path, Repath, Count
	};
	/** Links and polygons expose connections; tiles expose history, dirty sources and issues. */
	static TArray<ECardTab> GetCardTabs(bool bLinkCard, bool bPolygon, bool bPathfind = false);
	/** Pins the hit's polygon, link or tile, as a click on it does, and publishes its highlight. */
	void SelectItem(const FNavigationHoverHit& Hit);
	/** Unpins the selected item, as the card's Clear button does. */
	void ClearSelectedItem();
	/** Opens query evidence in the existing card without requiring a navmesh hit. */
	void ShowQueryDetails();
	/** Uses the inspector's role handler and selects a visible tab for in-process inspection. */
	void ShowPathfindingTarget(FNavigationPathfindingTarget Target, ECardTab Tab);
	FText GetPathfindingOwnerText() const;
	/** The requester name as a button that selects the object in the Rewind Debugger and filters the pathfind list to it. */
	TSharedRef<SWidget> MakePathfindingOwnerLink(TAttribute<EVisibility> Visibility);
	bool CanOpenPathfindingOwner() const;
	FReply OpenPathfindingOwner();
	FText GetPathfindingIdentityToolTip() const;
	FReply FocusPathfindingItem();
	/** True while the cards show their body; the one setting every card shares, saved per user. */
	bool AreCardsExpanded() const;
	/** Expands or collapses every card and saves the choice. */
	void SetCardsExpanded(bool bExpanded);
	/** Reads the instantiated pathfind controls without requiring a viewport or scene hit. */
	void CollectPathfindingWidgetDiagnostics(TArray<FString>& OutLines) const;

private:
	bool bPathfindingGeometryCard = false;
	/** Why the selected pathfind's polygon or link has no recorded shape; empty when it has one. */
	FText HistoricalGeometryReason;
	TSharedPtr<SVerticalBox> PathfindingContextHeader;
	void FillPathfindingContext(double CursorTime);
	void InspectPathfindingRole(FNavigationPathfindingTarget Target);
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNavigationPathfindingLayoutTest;
	friend class FNavigationPathfindingConnectionsTest;
	friend class FNavigationPathfindingItemTabsTest;
	friend class FNavigationPathfindingCursorMessageTest;
	friend class FNavigationPathfindingWidgetTest;
	friend class FNavigationSimpleLinkCardTest;
	friend class FNavigationLiveCardKeyTest;
	friend class FNavigationLiveDirtyThrottleCatchUpTest;
	friend class FNavigationCardFirstFrameTest;
	friend class FNavigationCardDisclosureTest;
#endif

	static constexpr int32 CardTabCount = static_cast<int32>(ECardTab::Count);
	FNavigationPathfindingTarget ViewportPreview;
	FNavigationViewportStateCache CursorStateCache;
	/** The world hint is a bound text attribute that Slate reads every frame. */
	mutable FNavigationViewportStateCache WorldHintStateCache;
	FNavigationViewportPickCache PickCache;

	/** Identifies the data the card reads; a change refreshes its texts, and rebuilds its widgets only when the content changed. */
	struct FCardKey
	{
		uint64 NavDataId = 0;
		FNavigationTileKey Tile;
		int32 PolygonIndex = INDEX_NONE;
		int32 LinkIndex = INDEX_NONE;
		double Time = 0.;
		uint64 Revision = MAX_uint64;
		uint64 PathfindingSelectionRevision = MAX_uint64;
		TRange<double> ViewRange = TRange<double>::All();
		/** Non-zero while recording is live; the card then refreshes at a fixed rate instead of on every revision. */
		int64 LiveEpoch = 0;

		bool operator==(const FCardKey& Other) const = default;
	};

	/** Zero while the recording is not live, else the index of the current refresh interval. */
	static int64 ComputeLiveCardEpoch(bool bLive, double NowSeconds, double RefreshSeconds);
	int64 GetLiveCardEpoch(double CursorTime, bool& bOutFollowingTail) const;
	/** Drops the inputs that change every frame during live recording and adds the refresh interval. */
	static void QuantizeCardKey(FCardKey& Key, int64 LiveEpoch, bool bFollowingTail);

	/** Cursor capture during a press must not change which target or pointer mode the click uses. */
	struct FPinInputSnapshot
	{
		FNavigationHoverHit Hit;
		FNavigationPathfindingHit PathfindingHit;
		TSharedPtr<const FNavigationPathfindingDrawData> PathfindingData;
		FNavigationHoverPick Pick;
		FVector2D Pointer = FVector2D::ZeroVector;
		FVector RayOrigin = FVector::ZeroVector;
		FVector RayDirection = FVector::ZeroVector;
		FIntPoint ViewportSize = FIntPoint::ZeroValue;
		FVector2f ScreenPosition = FVector2f::ZeroVector;
		FGeometry Geometry;
		bool bCrosshair = false;
		bool bPlayerView = false;
		uint64 Generation = MAX_uint64;
		uint64 WorldId = 0;
		uint64 SelectedTrackObjectId = 0;
		RewindDebugger::FObjectId Selection;
		TWeakObjectPtr<UWorld> World;
		TSharedPtr<const FNavigationTilePolygons> Polygons;
	};

	void ClearHover();
	bool UpdatePointerPick(SLevelViewport& LevelViewport, FViewport& ActiveViewport,
		const FNavigationHoverPointer& Pointer, const FNavigationCursorState& State);
	void BeginCardInput(const FPointerEvent& Event);
	void HandleCardInput(const FPointerEvent& Event, bool bDragged);
	bool IsPinInputOverViewport(const FPointerEvent& Event, bool bCrosshair) const;
	bool IsPinSnapshotCurrent() const;
	float GetInspectorTop() const;
	TSharedRef<SWidget> MakeShowMenu();
	FText GetShowLabel() const;
	bool IsLiveRecording() const;
	FSlateColor GetRecordingDotColor() const;
	/** True once the runtime confirms that polygons are being recorded. */
	static bool IsRecordingPolygons();
	/** Logs, at Verbose, the click and hover inputs behind the pin so a wrong pick can be traced to one of them. */
	void LogPin() const;
	void SelectHit(const FNavigationHoverHit& Hit);
	/** Selects the hit's exact polygon, link or tile; the card then reads State, whatever time that is. */
	void SelectHitAt(const FNavigationHoverHit& Hit, const FNavigationCursorState& State);
	/** Finds the selected link again in State, where a new snapshot can have moved its index. */
	void RefreshSelectedLink(const FNavigationCursorState& State);
	void PublishHighlight();
	bool IsCardShown() const;
	/** True while the mouse captor is the card or one of its controls. */
	bool HoldsCardCapture() const;
	/** True while the cursor is over the shown card or a card control holds the mouse. */
	bool IsCardUnderCursor() const;
	/** Rebuilds the card when the hit, the cursor time or the recorded data changed. */
	void UpdateCard(const FNavigationHoverHit& Hit, const FNavigationCursorState& State);
	/** Builds the hover ray from the player's view while playing in the viewport, else from the level editor camera. */
	bool GetHoverRay(SLevelViewport& LevelViewport, FViewport& ActiveViewport, const FVector2D& ScreenPosition,
		FVector& OutOrigin, FVector& OutDirection, FNavigationHoverPixelScale& OutPixelScale,
		bool& bOutPlayerView, FNavigationPathfindingPickView& OutPickView, bool bCrosshair) const;
	/** Refreshes the card texts, and rebuilds the tab widgets only when what they show changed. */
	void UpdateInspector(const FNavigationHoverHit& Hit, const FNavigationCursorState& State);
	void FillNavmeshTab(const FNavigationCursorMesh& Mesh);
	void FillAgentRow(const FNavigationCursorMesh& Mesh);
	void FillAreaTab(const FNavigationCursorMesh& Mesh, const FHistoricalItemMetadata& Metadata,
		const FNavigationTilePolygons* Polygons, int32 PolygonIndex);
	void FillTileTab(const FNavigationCursorTile& Tile, bool bInWindow);
	void FillLinkTab(const FNavigationRecordedLink& Link);
	void FillConnectionsTab(const FNavigationCursorMesh& Mesh, const TArray<FNavigationConnection>& Connections);
	EVisibility GetSelectedPathfindStripVisibility() const;
	FReply DeselectPathfind();
	TSharedRef<SWidget> MakePolygonRow(FNavigationPathfindingTarget Target, const FText& Label, const FText& ToolTip,
		const FText& SelectLabel, const TOptional<FBox>& FocusBounds = {});
	void FocusConnection(const FNavigationHoverHit& Hit, const FBox& Bounds);
	void FillDirtyTab();
	void FillIssuesTab(const TArray<const FNavigationActiveIssue*>& Issues);
	void UpdatePathfindInspector(TOptional<double> CursorTime = TOptional<double>());
	void FillPathfindTab(double CursorTime);
	TSharedRef<SWidget> MakeCardList(const TArray<TSharedRef<SWidget>>& Rows) const;
	/** A label and a value that wraps at the card width. */
	TSharedRef<SWidget> MakeKeyValue(const FText& Key, const FString& Value) const;
	/** Wrap width of the card with ReservedWidth pixels left for labels and padding. */
	TAttribute<float> GetCardWrapWidth(float ReservedWidth) const;
	ECardTab GetSelectedTab() const;
	FText GetWorldLabel() const;
	FText GetWorldHint() const;
	bool IsCurrentSession() const;
	bool IsHoverCurrent() const;
	TSharedPtr<FNavigationEventReadModel> Model;
	TWeakPtr<SLevelViewport> Viewport;
	TSharedPtr<SWidget> Inspector;
	TSharedPtr<SButton> ClearSelectionButton;
	uint64 PathfindingCardRevision = MAX_uint64;
	uint64 PathfindingModelRevision = MAX_uint64;
	double PathfindingInspectorTime = -DBL_MAX;
	uint64 PathfindingInspectorWorldId = MAX_uint64;
	uint32 PathfindingEvidenceKey = 0;
	uint64 PathfindingVerifiedModelRevision = MAX_uint64;
	uint64 PathfindingVerifiedDirtyCacheRevision = MAX_uint64;
	double PathfindingEvidenceBegin = -DBL_MAX;
	double PathfindingEvidenceEnd = -DBL_MAX;
	double PathfindingRebuildDueTime = -1.;
	/** How long the last card rebuild took, which sets how soon a live recording may trigger the next one. */
	double PathfindingLastBuildSeconds = 0.;
	double PathfindingLastBuildTime = -DBL_MAX;
	double PathfindingVerifyDueTime = -1.;
	static constexpr int32 ShowControlCount = 5;
	TSharedPtr<STextBlock> NavigationHeading;
	TSharedPtr<SButton> RecordButton;
	TSharedPtr<SImage> RecordDot;
	/** Whether RecordButton has the recording style. */
	bool bRecordButtonRecording = false;
	TSharedPtr<SComboButton> ShowDropdown;
	TSharedPtr<STextBlock> ShowDropdownLabel;
	TSharedPtr<STextBlock> WorldLabel;
	TSharedPtr<STextBlock> WorldHint;
	bool bPinMouseDownEligible = false;
	bool bPinMouseDownOverViewport = false;
	FPinInputSnapshot PinMouseDown;
	/** Holds the selected tab's panel; the other panels are detached so only one tab's rows can paint. */
	TSharedPtr<SBox> TabHost;
	ECardTab HostedTab = ECardTab::Count;
	void SyncTabHost();
	TSharedPtr<SVerticalBox> TabPanels[CardTabCount];
	TSharedPtr<SVerticalBox> EngineDetailsPanels[CardTabCount];
	SVerticalBox& GetEngineDetailsPanel(ECardTab Tab);
	TSharedPtr<SHorizontalBox> HeaderActions;
	/** Everything under a card's title row. Its visibility is set directly, never bound, so a collapsed body cannot paint for a frame. */
	TArray<TSharedPtr<SWidget>> CardBodyWidgets;
	TArray<TSharedPtr<SImage>> CardArrows;
	TSharedRef<SWidget> MakeCardDisclosureButton();
	void ApplyCardExpansion();
	FText TabLabels[CardTabCount];
	bool bTabVisible[CardTabCount] = {};
	ECardTab PolygonTab = ECardTab::Polygon;
	ECardTab LinkTab = ECardTab::Link;
	bool bLinkCard = false;
	FCardKey CardKey;
	/** Hash of what the tab widgets show; ages and counts are read through attributes instead. */
	uint32 CardContentKey = 0;
	int32 CardBuilds = 0;
	int32 PreparedCardBuilds = 0;
	double CardTime = 0.;
	/** The hovered tile's dirty sources, updated in place while the rows that read them stay. */
	TArray<TSharedRef<FNavigationDirtySourceSummary>> CardSources;
	TArray<FNavigationFocusTarget> CardIssueTargets;
	FNavigationHoverHit RowHover;
	float ViewportWidth = 0.f;
	float ViewportHeight = 0.f;
	bool bHasHit = false;
	bool bHoverCrosshair = false;
	bool bHoverPlayerView = false;
	/** The inputs of the last hover pointer, and whether the cursor state came from the player controller. */
	bool bHoverMouseCaptured = false;
	bool bHoverCursorVisible = true;
	bool bHoverCursorFromPlayer = false;
	FVector HoverPoint = FVector::ZeroVector;
	FNavigationHoverHit LastHit;
	FNavigationHoverHit HoverCandidate;
	FNavigationPathfindingHit PathfindingHover;
	TSharedPtr<const FNavigationPathfindingDrawData> PathfindingHoverData;
	TSharedPtr<const FNavigationTilePolygons> HoverPolygons;
	/** The inputs of the last hover pick, in viewport pixels for the pointer; the pin log reads them. */
	FNavigationHoverPick HoverPick;
	FVector2D HoverPointer = FVector2D::ZeroVector;
	FVector HoverRayOrigin = FVector::ZeroVector;
	FVector HoverRayDirection = FVector::ZeroVector;
	FIntPoint HoverViewportSize = FIntPoint::ZeroValue;
	TSharedPtr<IInputProcessor> InputProcessor;
	/** The newest Events-list pin request this overlay has seen. */
	uint64 HandledPinRequest = 0;
	/** True after a click chose LastHit; the card then keeps that item instead of following the cursor. */
	bool bItemSelected = false;
	/** The selected link's recorded shape, which finds it again when a new snapshot reorders the links. */
	FNavigationRecordedLink SelectedLink;
	uint64 HoverGeneration = MAX_uint64;
	uint64 HoverWorldRevision = MAX_uint64;
	/** A pin follows the shown world itself, not the revision, which also counts changes that leave the world as it was. */
	uint64 HoverWorldId = MAX_uint64;
	uint64 HoverEligibleRevision = MAX_uint64;
	RewindDebugger::FObjectId HoverSelection;
	FText Title;
	FText NavmeshChip;
	FText AreaChip;
	int32 IssueCount = 0;
	FText StateWord;
	FLinearColor StateColor = FLinearColor::White;
	FText StateAge;
};
