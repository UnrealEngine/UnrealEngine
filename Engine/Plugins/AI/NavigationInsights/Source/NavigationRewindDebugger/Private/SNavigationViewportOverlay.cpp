// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNavigationViewportOverlay.h"

#include "Algo/Find.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IRewindDebugger.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "LevelEditorViewport.h"
#include "Math/Color.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshPath.h"
#include "NavigationHistoricalGeometry.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingWidgets.h"
#include "NavigationPerfStats.h"
#include "SNavigationPathfindingBrowser.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "NavigationPathfindingPresentation.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "NavigationRecordingControl.h"
#include "NavigationRewindLog.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"
#include "RewindDebuggerTrack.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "SceneView.h"
#include "SessionInfo.h"
#include "SLevelViewport.h"
#include "Styling/AppStyle.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Styling/CoreStyle.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UnrealClient.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SViewport.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "NavigationViewport"

namespace UE::Navigation::Rewind
{
	static const FLinearColor DimTextColor(0.6f, 0.64f, 0.68f);
	/** Fits the Focus and Select buttons at their full labels. */
	static constexpr float DirtyActionsWidth = 150.f;
	static const FLinearColor IssueTextColor(1.f, 0.6f, 0.65f);
	static constexpr double PinClickTolerance = 4.;
	static const FLinearColor RecordingDotColor(0.84f, 0.4f, 0.4f);
	static const FLinearColor IdleRecordingDotColor(0.45f, 0.45f, 0.45f);

	/** The Record polygons button while it records: a dark red fill with a red border, so recording is obvious. */
	const FButtonStyle& GetRecordingButtonStyle()
	{
		static const FButtonStyle Style = []()
		{
			// SButton's default style, which the idle button keeps.
			FButtonStyle Result = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
			const FLinearColor Border(FColor(165, 68, 68));
			Result.SetNormal(FSlateRoundedBoxBrush(FLinearColor(FColor(107, 42, 42)), 4.f, Border, 1.f));
			Result.SetHovered(FSlateRoundedBoxBrush(FLinearColor(FColor(128, 52, 52)), 4.f, Border, 1.f));
			Result.SetPressed(FSlateRoundedBoxBrush(FLinearColor(FColor(90, 35, 35)), 4.f, Border, 1.f));
			return Result;
		}();
		return Style;
	}

	/** Seconds between re-reads of the pathfind card evidence and the viewport pick while recording is live. */
	static constexpr double GLiveReadSeconds = 0.5;
	static float GLiveCardRefreshSeconds = 2.f;
	static FAutoConsoleVariableRef CVarLiveCardRefreshSeconds(
		TEXT("NavigationRewind.LiveCardRefreshSeconds"),
		GLiveCardRefreshSeconds,
		TEXT("Seconds between pathfind card rebuilds while recording is live and only unrelated model data changed. 0 rebuilds on every model change."),
		ECVF_Default);

	class SConnectionRow : public SButton
	{
	public:
		SLATE_BEGIN_ARGS(SConnectionRow) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_EVENT(FSimpleDelegate, OnEnter)
			SLATE_EVENT(FSimpleDelegate, OnLeave)
			SLATE_EVENT(FSimpleDelegate, OnSelect)
		SLATE_END_ARGS()

		void Construct(const FArguments& Arguments)
		{
			SButton::Construct(SButton::FArguments().ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(2.f).OnHovered(Arguments._OnEnter).OnUnhovered(Arguments._OnLeave)
				.OnClicked_Lambda([Select = Arguments._OnSelect]()
				{
					Select.ExecuteIfBound();
					return FReply::Handled();
				})[Arguments._Content.Widget]);
		}
	};

	class FCardInputProcessor : public IInputProcessor
	{
	public:
		TFunction<void(const FPointerEvent&)> OnMouseDown;
		TFunction<void(const FPointerEvent&, bool)> OnMouseUp;
		virtual void Tick(float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
		{
		}
		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				DownPosition = Event.GetScreenSpacePosition();
				AccumulatedPosition = DownPosition;
				bTracking = true;
				bDragged = false;
				OnMouseDown(Event);
			}

			return false;
		}
		virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
		{
			if (bTracking)
			{
				// Raw input keeps the screen position parked while the camera moves.
				AccumulatedPosition += Event.GetCursorDelta();
				bDragged |= !SNavigationViewportOverlay::IsPinClick(DownPosition, AccumulatedPosition)
					|| !SNavigationViewportOverlay::IsPinClick(DownPosition, Event.GetScreenSpacePosition());
			}

			return false;
		}
		virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() == EKeys::LeftMouseButton && bTracking)
			{
				bTracking = false;
				bDragged |= !SNavigationViewportOverlay::IsPinClick(DownPosition, Event.GetScreenSpacePosition());
				OnMouseUp(Event, bDragged);
			}

			return false;
		}
		virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
		{
			HandleMouseButtonDownEvent(SlateApp, Event);

			return false;
		}

	private:
		FVector2f DownPosition = FVector2f::ZeroVector;
		FVector2f AccumulatedPosition = FVector2f::ZeroVector;
		bool bTracking = false;
		bool bDragged = false;
	};

	static bool IntersectTriangle(const FVector& Origin, const FVector& Direction,
		const FVector& A, const FVector& B, const FVector& C, double& OutDistance)
	{
		const FVector Edge1 = B - A;
		const FVector Edge2 = C - A;
		const FVector Cross = FVector::CrossProduct(Direction, Edge2);
		const double Determinant = FVector::DotProduct(Edge1, Cross);
		if (FMath::Abs(Determinant) < 1.e-10)
		{
			return false;
		}
		const double Inverse = 1. / Determinant;
		const FVector Relative = Origin - A;
		const double U = FVector::DotProduct(Relative, Cross) * Inverse;
		const FVector Q = FVector::CrossProduct(Relative, Edge1);
		const double V = FVector::DotProduct(Direction, Q) * Inverse;
		OutDistance = FVector::DotProduct(Edge2, Q) * Inverse;
		return U >= 0. && V >= 0. && U + V <= 1. && OutDistance >= 0.;
	}

	static double IntersectBox(const FVector& Origin, const FVector& Direction, const FBox& Box)
	{
		double Near = -DBL_MAX;
		double Far = DBL_MAX;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (FMath::Abs(Direction[Axis]) < 1.e-10)
			{
				if (Origin[Axis] < Box.Min[Axis] || Origin[Axis] > Box.Max[Axis])
				{
					return DBL_MAX;
				}
				continue;
			}
			const double A = (Box.Min[Axis] - Origin[Axis]) / Direction[Axis];
			const double B = (Box.Max[Axis] - Origin[Axis]) / Direction[Axis];
			Near = FMath::Max(Near, FMath::Min(A, B));
			Far = FMath::Min(Far, FMath::Max(A, B));
			if (Near > Far)
			{
				return DBL_MAX;
			}
		}
		return Near >= 0. ? Near : Far >= 0. ? Far : DBL_MAX;
	}

	struct FAreaDescription
	{
		FString Name;
		FString Description;
		FString Cost;
		FString Flags;
	};

	static FAreaDescription DescribeArea(const FNavigationCursorMesh& Mesh, TOptional<uint8> AreaId)
	{
		FAreaDescription Result;
		if (!AreaId.IsSet())
		{
			Result.Name = LOCTEXT("AreaNotRecorded", "Not recorded").ToString();
			return Result;
		}

		const uint8 Area = AreaId.GetValue();
		const FString* const Path = Mesh.AreaClasses.Find(Area);
		UClass* const Class = Path ? FindObject<UClass>(nullptr, **Path) : nullptr;
		if (!Class)
		{
			int32 Dot = INDEX_NONE;
			Result.Name = !Path ? FString::Printf(TEXT("Area %u"), Area) : Path->FindLastChar(TEXT('.'), Dot) ? Path->Mid(Dot + 1) : *Path;
			Result.Description = TEXT("Area properties are not available in this editor.");
			return Result;
		}

		Result.Name = Class->GetDisplayNameText().ToString();
		Result.Name.RemoveFromStart(TEXT("Nav Area "));
		Result.Description = Class->GetToolTipText().ToString();
		const UObject* const Defaults = Class->GetDefaultObject(false);
		if (!Defaults)
		{
			return Result;
		}

		TArray<FString> Flags;
		for (TFieldIterator<FBoolProperty> Property(Class); Property; ++Property)
		{
			// Config-only properties, such as the legacy bSupportsAgent bits, are not area settings users edit.
			if (Property->HasAnyPropertyFlags(CPF_Edit) && Property->GetPropertyValue_InContainer(Defaults))
			{
				Flags.Add(Property->GetDisplayNameText().ToString());
			}
		}
		Result.Flags = FString::Join(Flags, TEXT(", "));
		double Costs[2] = {-1., -1.};
		const FName CostNames[] = {FName("DefaultCost"), FName("FixedAreaEnteringCost")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(CostNames); ++Index)
		{
			const FNumericProperty* const Property = FindFProperty<FNumericProperty>(Class, CostNames[Index]);
			if (Property && Property->IsFloatingPoint())
			{
				Costs[Index] = Property->GetFloatingPointPropertyValue(Property->ContainerPtrToValuePtr<void>(Defaults));
			}
		}
		if (Costs[0] >= 0.)
		{
			Result.Cost = Costs[1] >= 0. ? FString::Printf(TEXT("%g, Entering cost %g"), Costs[0], Costs[1]) : FString::Printf(TEXT("%g"), Costs[0]);
		}
		return Result;
	}

	static FString DescribeDirtyReason(ENavigationDirtyFlag Flags)
	{
		const bool bGeometry = EnumHasAnyFlags(Flags, ENavigationDirtyFlag::Geometry);
		const bool bArea = EnumHasAnyFlags(Flags, ENavigationDirtyFlag::DynamicModifier);
		FString Reason = bGeometry && bArea ? TEXT("geometry and area changed") : bGeometry ? TEXT("geometry changed") :
			bArea ? TEXT("area changed only") : TEXT("");
		if (EnumHasAnyFlags(Flags, ENavigationDirtyFlag::NavigationBounds))
		{
			Reason += Reason.IsEmpty() ? TEXT("navigation bounds changed") : TEXT(", navigation bounds changed");
		}
		return Reason;
	}

	static FString DescribeTiles(int32 Tiles)
	{
		return Tiles == 1 ? FString(TEXT("1 tile")) : FString::Printf(TEXT("%d tiles"), Tiles);
	}

	/** The minimum width leaves room for every tab label; 28 is the card's margin and padding. */
	static float GetCardWidth(float ViewportWidth)
	{
		return FMath::Clamp(ViewportWidth - 28.f, 420.f, 500.f);
	}

	static FString FormatCardAge(double CursorTime, double Time)
	{
		const double Delta = CursorTime - Time;
		if (FMath::Abs(Delta) < 0.05)
		{
			return TEXT("now");
		}
		return Delta < 0. ? FString::Printf(TEXT("in %.1f s"), -Delta) : FString::Printf(TEXT("%.1f s ago"), Delta);
	}

	/** The local player whose camera the viewport shows while playing in it; bOutPlayerView is false for the level editor camera. */
	static ULocalPlayer* GetPlayViewPlayer(SLevelViewport& LevelViewport, FViewport& Viewport,
		const FVector2D& Position, bool& bOutPlayerView, bool bCrosshair = true)
	{
		UGameViewportClient* const PlayClient = LevelViewport.IsPlayInEditorViewportActive() ? LevelViewport.GetPlayClient() : nullptr;
		bOutPlayerView = PlayClient && !(GEditor && GEditor->bIsSimulatingInEditor);
		const UGameInstance* const GameInstance = bOutPlayerView ? PlayClient->GetGameInstance() : nullptr;
		if (!GameInstance)
		{
			return nullptr;
		}

		if (bCrosshair && Viewport.HasMouseCapture())
		{
			ULocalPlayer* const Player = GameInstance->GetFirstGamePlayer();
			const APlayerController* const Controller = Player ? Player->GetPlayerController(nullptr) : nullptr;
			if (Controller && !Controller->ShouldShowMouseCursor())
			{
				return Player;
			}
		}

		const FIntPoint Size = Viewport.GetSizeXY();
		if (Size.X <= 0 || Size.Y <= 0)
		{
			return nullptr;
		}

		const FVector2D Normalized(Position.X / Size.X, Position.Y / Size.Y);
		for (ULocalPlayer* const Player : GameInstance->GetLocalPlayers())
		{
			if (Player && Normalized.X >= Player->Origin.X && Normalized.Y >= Player->Origin.Y
				&& Normalized.X < Player->Origin.X + Player->Size.X && Normalized.Y < Player->Origin.Y + Player->Size.Y)
			{
				return Player;
			}
		}

		return nullptr;
	}

	/** How the source was added, what its newest request marked and why, and how far its rebuild got at the cursor. */
	static FString DescribeDirtySource(const FNavigationDirtySourceSummary& Source)
	{
		const FNavigationDirtyTotals& Totals = Source.Totals;
		TArray<FString> Details;
		Details.Add(Source.bSpawnedAtRuntime ? TEXT("spawned at runtime") : TEXT("placed"));
		Details.Add(DescribeTiles(Totals.LastTiles));
		const FString Reason = DescribeDirtyReason(Totals.LastFlags);
		if (!Reason.IsEmpty())
		{
			Details.Add(Reason);
		}
		if (!Totals.bLastProgressRetained && Totals.LastWaitingTiles == INDEX_NONE)
		{
			Details.Add(TEXT("rebuild progress no longer retained"));
		}
		else if (Totals.LastWaitingTiles == 0 || (Totals.LastWaitingTiles == INDEX_NONE && Totals.LastCompletedTime >= Totals.LastTime))
		{
			// The rebuild time needs a recorded rebuild of every marked tile, so a request with no waiting tile can lack it.
			Details.Add(Totals.LastCompletedTime >= Totals.LastTime ?
				FString::Printf(TEXT("rebuilt after %.2f s"), Totals.LastCompletedTime - Totals.LastTime) : FString(TEXT("rebuilt")));
		}
		else if (Totals.LastWaitingTiles > 0 && Totals.LastTiles > 0)
		{
			Details.Add(FString::Printf(TEXT("%d of %d rebuilt"), FMath::Max(Totals.LastTiles - Totals.LastWaitingTiles, 0), Totals.LastTiles));
		}
		else
		{
			Details.Add(TEXT("tiles still waiting"));
		}
		return FString::Join(Details, TEXT(", "));
	}

	/** Ambiguous identity and geometry matches cannot keep the selected link. */
	static int32 FindSelectedLink(const FNavigationTilePolygons& Polygons, const FNavigationRecordedLink& Selected)
	{
		int32 Match = INDEX_NONE;
		for (int32 Index = 0; Index < Polygons.Links.Num(); ++Index)
		{
			const FNavigationRecordedLink& Link = Polygons.Links[Index];
			if (Link.Id != Selected.Id || Link.bSegment != Selected.bSegment
				|| !Link.Start.Equals(Selected.Start, 1.) || !Link.End.Equals(Selected.End, 1.)
				|| (Link.bSegment && (!Link.SecondaryStart.Equals(Selected.SecondaryStart, 1.)
					|| !Link.SecondaryEnd.Equals(Selected.SecondaryEnd, 1.))))
			{
				continue;
			}
			if (Match != INDEX_NONE)
			{
				return INDEX_NONE;
			}
			Match = Index;
		}

		return Match;
	}

	static bool IsInViewerWindow(const FNavigationCursorMesh& Mesh, const FNavigationTileKey& TileKey)
	{
		return Mesh.IsTileGeometryVisible(TileKey);
	}

	static TSharedRef<SWidget> MakeButton(const FText& Label, TFunction<void()> OnClicked, bool bEnabled = true,
		const FText& DisabledReason = FText())
	{
		return SNew(SButton).Text(Label).IsEnabled(bEnabled).ContentPadding(FMargin(4.f, 0.f))
			.ToolTipText(bEnabled ? FText() : DisabledReason)
			.OnClicked_Lambda([OnClicked]()
			{
				OnClicked();
				return FReply::Handled();
			});
	}

}

FNavigationHoverPointer SNavigationViewportOverlay::GetHoverPointer(bool bMouseCaptured, bool bCursorVisible,
	const FIntPoint& ViewportSize, const FIntPoint& MousePosition)
{
	FNavigationHoverPointer Pointer;
	// The OS cursor stays parked where capture began while the game hides it, so it no longer marks the aim.
	Pointer.bCrosshair = bMouseCaptured && !bCursorVisible;
	Pointer.Position = Pointer.bCrosshair ? FVector2D(ViewportSize) * 0.5 : FVector2D(MousePosition);
	return Pointer;
}

TArray<SNavigationViewportOverlay::ECardTab> SNavigationViewportOverlay::GetCardTabs(bool bLinkCard, bool bPolygon, bool bPathfind)
{
	TArray<ECardTab> Tabs = bLinkCard ? TArray<ECardTab>{ECardTab::Link, ECardTab::Connections} :
		bPolygon ? TArray<ECardTab>{ECardTab::Polygon, ECardTab::Connections, ECardTab::Tile, ECardTab::Dirty, ECardTab::Issues} :
		TArray<ECardTab>{ECardTab::Tile, ECardTab::Dirty, ECardTab::Issues};
	if (bPathfind)
	{
		Tabs.Add(ECardTab::Pathfind);
	}

	return Tabs;
}

bool SNavigationViewportOverlay::IsPinClick(const FVector2f& DownPosition, const FVector2f& Position)
{
	return FVector2f::DistSquared(DownPosition, Position)
		<= UE::Navigation::Rewind::PinClickTolerance * UE::Navigation::Rewind::PinClickTolerance;
}

void SNavigationViewportOverlay::Construct(const FArguments& Arguments)
{
	using namespace UE::Navigation::Rewind;
	Model = Arguments._Model;
	Viewport = Arguments._Viewport;
	HandledPinRequest = Model->PinRequest.Id;
	const TSharedRef<FCardInputProcessor> CardInput = MakeShared<FCardInputProcessor>();
	const TWeakPtr<SNavigationViewportOverlay> WeakThis = SharedThis(this);
	CardInput->OnMouseDown = [WeakThis](const FPointerEvent& Event)
	{
		const TSharedPtr<SNavigationViewportOverlay> Widget = WeakThis.Pin();
		if (Widget)
		{
			Widget->BeginCardInput(Event);
		}
	};
	CardInput->OnMouseUp = [WeakThis](const FPointerEvent& Event, bool bDragged)
	{
		const TSharedPtr<SNavigationViewportOverlay> Widget = WeakThis.Pin();
		if (Widget)
		{
			Widget->HandleCardInput(Event, bDragged);
		}
	};
	InputProcessor = CardInput;
	FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor);
	SetVisibility(EVisibility::SelfHitTestInvisible);
	TSharedRef<SHorizontalBox> Chips = SNew(SHorizontalBox);
	Chips->AddSlot().AutoWidth().VAlign(VAlign_Center)
	[
		SAssignNew(NavigationHeading, STextBlock).Text(LOCTEXT("Navigation", "Navigation"))
	];
	Chips->AddSlot().AutoWidth().Padding(8.f, 0.f).VAlign(VAlign_Center)
	[
		SAssignNew(RecordButton, SButton)
		.ToolTipText(FNavigationRecordingControl::GetPolygonsRecordingTooltip())
		.Visibility_Lambda([this]()
		{
			return IsLiveRecording() ? EVisibility::Visible : EVisibility::Collapsed;
		})
		.OnClicked_Lambda([]()
		{
			const FNavigationPolygonControlStatus Status = FNavigationRecordingControl::GetStatus();
			FNavigationRecordingControl::SetPolygonsEnabled(!Status.bDesiredEnabled);

			return FReply::Handled();
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 5.f, 0.f)
			[
				SAssignNew(RecordDot, SImage).Image(FAppStyle::GetBrush("Icons.FilledCircle"))
				.DesiredSizeOverride(FVector2D(7.f, 7.f))
				.ColorAndOpacity(this, &SNavigationViewportOverlay::GetRecordingDotColor)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text_Lambda([this]()
				{
					return IsRecordingPolygons() ? LOCTEXT("RecordingPolygons", "Recording polygons")
						: LOCTEXT("RecordPolygons", "Record polygons");
				})
			]
		]
	];
	Chips->AddSlot().AutoWidth().Padding(4.f, 0.f).VAlign(VAlign_Center)
	[
		SAssignNew(ShowDropdown, SComboButton)
		.OnGetMenuContent(this, &SNavigationViewportOverlay::MakeShowMenu)
		.ButtonContent()
		[
			SAssignNew(ShowDropdownLabel, STextBlock).Text(this, &SNavigationViewportOverlay::GetShowLabel)
		]
	];
	Chips->AddSlot().AutoWidth().Padding(8.f, 0.f).VAlign(VAlign_Center)
	[
		SAssignNew(WorldLabel, STextBlock).Text(this, &SNavigationViewportOverlay::GetWorldLabel)
		.ToolTip(SNew(SToolTip)
		[
			SAssignNew(WorldHint, STextBlock).Text(this, &SNavigationViewportOverlay::GetWorldHint).AutoWrapText(true)
		])
	];

	const FSlateBrush* const ChipBrush = FAppStyle::GetBrush("ToolPanel.DarkGroupBorder");
	TSharedRef<SWrapBox> Tabs = SNew(SWrapBox).UseAllottedSize(true);
	// Only the selected tab's panel is a child of the card; the others stay detached until selected, so a frame can
	// never paint rows of two tabs, and no row depends on a bound attribute that Slate evaluates a frame later.
	TSharedRef<SBox> Panels = SAssignNew(TabHost, SBox);
	for (int32 Index = 0; Index < CardTabCount; ++Index)
	{
		SAssignNew(TabPanels[Index], SVerticalBox);
	}

	const ECardTab TabOrder[] = {ECardTab::Link, ECardTab::Polygon, ECardTab::Connections,
		ECardTab::Tile, ECardTab::Dirty, ECardTab::Issues, ECardTab::Pathfind,
		ECardTab::Pathfind, ECardTab::Endpoints, ECardTab::Path, ECardTab::Repath,
		ECardTab::Issues, ECardTab::Dirty, ECardTab::Connections};
	for (int32 OrderIndex = 0; OrderIndex < UE_ARRAY_COUNT(TabOrder); ++OrderIndex)
	{
		const ECardTab Tab = TabOrder[OrderIndex];
		const int32 Index = static_cast<int32>(Tab);
		const bool bQueryTabs = OrderIndex >= 7;
		Tabs->AddSlot().Padding(0.f, 0.f, 2.f, 0.f)
		[
			SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox").HAlign(HAlign_Center)
			.Visibility_Lambda([this, Index, bQueryTabs]()
			{
				return bTabVisible[Index] &&
					(Model->GetPathfindingViewModel().bQueryDetails && !bPathfindingGeometryCard) == bQueryTabs ?
					EVisibility::Visible : EVisibility::Collapsed;
			})
			.IsChecked_Lambda([this, Tab]()
			{
				return GetSelectedTab() == Tab ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this, Tab](ECheckBoxState)
			{
				(bLinkCard ? LinkTab : PolygonTab) = Tab;
				SyncTabHost();
			})
			.ToolTipText_Lambda([Tab]()
			{
				return Tab == ECardTab::Dirty ? FText::Format(LOCTEXT("DirtyHistoryWindow",
					"Navmesh changes during the {0} seconds before the cursor. Older requests are outside this window."),
					FText::AsNumber(GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds)) : FText::GetEmpty();
			})
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8.5f))
				.Text_Lambda([this, Index]()
				{
					return TabLabels[Index];
				})
			]
		];
	}

	TSharedPtr<SHorizontalBox> ChipsRow;
	TSharedPtr<SHorizontalBox> StateRow;
	TSharedPtr<SScrollBox> CardScroll;
	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0.f, 4.f)
		[SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(4.f)[Chips]]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(TAttribute<FMargin>::CreateLambda([this]()
		{
			return FMargin(8.f, GetInspectorTop(), 8.f, 8.f);
		}))
		[
			SAssignNew(Inspector, SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).Padding(1.f)
			.BorderBackgroundColor_Lambda([this]()
			{
				return bItemSelected ? FLinearColor::White : FLinearColor(0.25f, 0.25f, 0.25f);
			})
			.Visibility_Lambda([this]()
			{
				return IsCardShown() ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(6.f)
				[
				// The minimum width keeps the inspection controls usable in a small viewport.
				// A collapsed card shrinks to its title row, up to the expanded width.
				SNew(SBox).WidthOverride_Lambda([this]()
				{
					return AreCardsExpanded() ? FOptionalSize(GetCardWidth(ViewportWidth)) : FOptionalSize();
				})
				.MaxDesiredWidth_Lambda([this]()
				{
					return FOptionalSize(GetCardWidth(ViewportWidth));
				})
				.MaxDesiredHeight_Lambda([this]()
				{
					return FOptionalSize(FMath::Max(160.f, ViewportHeight - GetInspectorTop() - 16.f));
				})
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
					[
						SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(4.f, 2.f)
						.Visibility(this, &SNavigationViewportOverlay::GetSelectedPathfindStripVisibility)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
							[
								SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
								.Text_Lambda([this]()
								{
									const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
									return FText::Format(LOCTEXT("SelectedPathfind", "Selected: Pathfind #{0}  {1}"),
										View.GetIdText(View.SelectedQuery.QueryId), GetPathfindingOwnerText());
								})
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
							[
								SNew(SNavigationPathfindingAction).Text(LOCTEXT("InspectSelectedPathfind", "Inspect"))
								.OnClicked_Lambda([this]()
								{
									ShowQueryDetails();
									return FReply::Handled();
								})
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(SNavigationPathfindingAction).Text(LOCTEXT("DeselectPathfind", "Deselect"))
								.ToolTipText(LOCTEXT("DeselectPathfindTip", "Stop drawing this pathfind and clear its item selection."))
								.OnClicked(this, &SNavigationViewportOverlay::DeselectPathfind)
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(PathfindingContextHeader, SVerticalBox)]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SVerticalBox).Visibility_Lambda([this]()
						{
							return Model->GetPathfindingViewModel().bQueryDetails && !bPathfindingGeometryCard ?
								EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
						})
						+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
						[
							SNew(SHorizontalBox).Visibility_Lambda([this]()
							{
								return Model->GetPathfindingViewModel().SelectedItem.Kind !=
									ENavigationPathfindingTargetKind::Query ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
							})
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
							SNew(SNavigationPathfindingAction).Text_Lambda([this]()
							{
								return UE::Navigation::Rewind::GetPathfindingItemTitle(
									{Model->GetPathfindingViewModel().SelectedQuery}, 0);
							})
							.ToolTipText(LOCTEXT("InspectParent", "Inspect and select the whole pathfind."))
							.Visibility_Lambda([this]()
							{
								return Model->GetPathfindingViewModel().SelectedItem.Kind !=
									ENavigationPathfindingTargetKind::Query ? EVisibility::Visible : EVisibility::Collapsed;
							})
							.OnClicked_Lambda([this]()
							{
								ShowQueryDetails();
								return FReply::Handled();
							})
							]
							+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(4.f, 0.f)
							[MakePathfindingOwnerLink(EVisibility::Visible)]
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[MakeCardDisclosureButton()]
							+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
							[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
							.Text_Lambda([this]() { return Title; }).AutoWrapText(true)]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
							[
								SNew(SNavigationPathfindingAction).Text(LOCTEXT("ItemFocus", "Focus"))
								.IsEnabled_Lambda([this]()
								{
									const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
									return FNavigationObjectResolver::CanFocusCamera() && View.GetItemBounds(View.SelectedItem).IsValid;
								})
								.ToolTipText(LOCTEXT("ItemFocusTip", "Frame the recorded item. Disabled when no geometry is available."))
								.OnClicked(this, &SNavigationViewportOverlay::FocusPathfindingItem)
							]
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
							[
								SNew(SNavigationPathfindingAction).Text(LOCTEXT("DeselectPathfind", "Deselect"))
								.ToolTipText(LOCTEXT("DeselectPathfindTip", "Stop drawing this pathfind and clear its item selection."))
								.OnClicked(this, &SNavigationViewportOverlay::DeselectPathfind)
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
						[MakePathfindingOwnerLink(TAttribute<EVisibility>::CreateLambda([this]()
						{
							return Model->GetPathfindingViewModel().SelectedItem.Kind ==
								ENavigationPathfindingTargetKind::Query ? EVisibility::Visible : EVisibility::Collapsed;
						}))]
						+ SVerticalBox::Slot().AutoHeight()
						[SNew(STextBlock).Text_Lambda([this]() { return NavmeshChip; })
						.Visibility_Lambda([this]()
						{
							return NavmeshChip.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
						})]
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						// No padding of its own: every card row starts at the card's edge padding.
						SNew(SBorder).BorderImage(FAppStyle::GetNoBrush()).Padding(0.f)
						.Visibility_Lambda([this]()
						{
							return Model->GetPathfindingViewModel().bQueryDetails && !bPathfindingGeometryCard ?
								EVisibility::Collapsed : EVisibility::Visible;
						})
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight()
							[
								SAssignNew(ChipsRow, SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
								[
									SNew(SBorder).BorderImage(ChipBrush).Padding(FMargin(6.f, 1.f)).Visibility(EVisibility::Collapsed)
									[
										SNew(STextBlock).Text_Lambda([this]()
										{
											return NavmeshChip;
										})
									]
								]
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
								[
									SNew(SBorder).BorderImage(ChipBrush).Padding(FMargin(6.f, 1.f))
									.Visibility_Lambda([this]()
									{
										return AreaChip.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
									})
									[
										SNew(STextBlock).Text_Lambda([this]()
										{
											return AreaChip;
										})
									]
								]
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SNew(SBorder).BorderImage(ChipBrush).Padding(FMargin(6.f, 1.f))
									.Visibility_Lambda([this]()
									{
										return EVisibility::Collapsed;
									})
									[
										SNew(STextBlock).ColorAndOpacity(IssueTextColor).Text_Lambda([this]()
										{
											return IssueCount == 1 ? LOCTEXT("OneIssue", "1 issue") :
												FText::Format(LOCTEXT("Issues", "{0} issues"), IssueCount);
										})
									]
								]
							]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 2.f)
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
								[MakeCardDisclosureButton()]
								+ SHorizontalBox::Slot().FillWidth(1.f)
								[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11)).AutoWrapText(true)
								.Text_Lambda([this]()
								{
									return Title;
								})]
								+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f).VAlign(VAlign_Center)
								[SAssignNew(HeaderActions, SHorizontalBox)]
								+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f).VAlign(VAlign_Center)
								[SNew(STextBlock).Text(LOCTEXT("ClickToSelect", "Click to select"))
								.ColorAndOpacity(UE::Navigation::Rewind::DimTextColor)
								.Visibility_Lambda([this]()
								{
									return bItemSelected ? EVisibility::Collapsed : EVisibility::Visible;
								})]
								+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
								[SAssignNew(ClearSelectionButton, SButton).Text(LOCTEXT("ClearSelection", "Clear"))
								.Visibility_Lambda([this]()
								{
									return bItemSelected ? EVisibility::Visible : EVisibility::Collapsed;
								}).OnClicked_Lambda([this]()
								{
									ClearSelectedItem();
									return FReply::Handled();
								})]
							]
							+ SVerticalBox::Slot().AutoHeight()
							[
								SAssignNew(StateRow, SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
								[
									SNew(SBorder).BorderImage(ChipBrush).Padding(FMargin(6.f, 0.f))
									[
										SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
										.ColorAndOpacity_Lambda([this]()
										{
											return FSlateColor(StateColor);
										})
										.Text_Lambda([this]()
										{
											return StateWord;
										})
									]
								]
								+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
								[
									SNew(STextBlock).ColorAndOpacity(DimTextColor).AutoWrapText(true).Text_Lambda([this]()
									{
										return StateAge;
									})
								]
							]
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)[Tabs]
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						SAssignNew(CardScroll, SScrollBox).ScrollBarThickness(FVector2f(9.f, 9.f))
						+ SScrollBox::Slot().Padding(0.f, 2.f).HAlign(HAlign_Left)
						[
							SNew(SBox).WidthOverride_Lambda([this]()
							{
								return Model->GetPathfindingViewModel().bQueryDetails ?
									FOptionalSize(GetCardWidth(ViewportWidth) - 20.f) : FOptionalSize();
							})[Panels]
						]
					]
				]
				]
			]
		]
	];
	CardBodyWidgets = {PathfindingContextHeader, ChipsRow, StateRow, Tabs, CardScroll};
	ApplyCardExpansion();
	SyncTabHost();
}

#if WITH_DEV_AUTOMATION_TESTS
FNavigationScopedCardExpansion::FNavigationScopedCardExpansion(bool bExpanded)
	: bPrevious(GetDefault<UNavigationRewindSettings>()->bCardsExpanded)
{
	GetMutableDefault<UNavigationRewindSettings>()->bCardsExpanded = bExpanded;
}

FNavigationScopedCardExpansion::~FNavigationScopedCardExpansion()
{
	GetMutableDefault<UNavigationRewindSettings>()->bCardsExpanded = bPrevious;
}
#endif

bool SNavigationViewportOverlay::AreCardsExpanded() const
{
	return GetDefault<UNavigationRewindSettings>()->bCardsExpanded;
}

void SNavigationViewportOverlay::SetCardsExpanded(bool bExpanded)
{
	UNavigationRewindSettings* const Settings = GetMutableDefault<UNavigationRewindSettings>();
	if (Settings->bCardsExpanded != bExpanded)
	{
		Settings->bCardsExpanded = bExpanded;
		Settings->SaveConfig();
	}
	ApplyCardExpansion();
}

void SNavigationViewportOverlay::ApplyCardExpansion()
{
	const bool bExpanded = AreCardsExpanded();
	const FExpandableAreaStyle& Style = FAppStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea");
	for (const TSharedPtr<SWidget>& Widget : CardBodyWidgets)
	{
		if (Widget)
		{
			Widget->SetVisibility(bExpanded ? EVisibility::Visible : EVisibility::Collapsed);
		}
	}
	for (const TSharedPtr<SImage>& Arrow : CardArrows)
	{
		Arrow->SetImage(bExpanded ? &Style.ExpandedImage : &Style.CollapsedImage);
	}
}

TSharedRef<SWidget> SNavigationViewportOverlay::MakeCardDisclosureButton()
{
	const FExpandableAreaStyle& Style = FAppStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea");
	TSharedPtr<SImage> Arrow;
	TSharedRef<SWidget> Button = SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").ForegroundColor(FSlateColor::UseForeground())
		.ContentPadding(FMargin(0.f, 0.f, 4.f, 0.f))
		.ToolTipText(LOCTEXT("CardDisclosureTip", "Show or hide the card details. Applies to every card."))
		.OnClicked_Lambda([this]()
		{
			SetCardsExpanded(!AreCardsExpanded());
			return FReply::Handled();
		})
		[
			SAssignNew(Arrow, SImage).Image(AreCardsExpanded() ? &Style.ExpandedImage : &Style.CollapsedImage)
		];
	CardArrows.Add(Arrow);
	return Button;
}

void SNavigationViewportOverlay::SyncTabHost()
{
	const ECardTab Selected = GetSelectedTab();
	if (HostedTab != Selected)
	{
		HostedTab = Selected;
		TabHost->SetContent(TabPanels[static_cast<int32>(Selected)].ToSharedRef());
	}
}

void SNavigationDisclosure::Construct(const FArguments& Arguments)
{
	const FExpandableAreaStyle& Style = FAppStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea");
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SButton).ButtonStyle(FCoreStyle::Get(), "NoBorder").ForegroundColor(FSlateColor::UseForeground())
			.ContentPadding(0.f)
			.OnClicked_Lambda([this]()
			{
				SetExpanded(!IsExpanded());
				return FReply::Handled();
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
				[SAssignNew(Arrow, SImage).Image(&Style.CollapsedImage)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(Arguments._Heading)]
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[SAssignNew(Body, SBox).Visibility(EVisibility::Collapsed)[Arguments._Content.Widget]]
	];
}

bool SNavigationDisclosure::IsExpanded() const
{
	return Body->GetVisibility() != EVisibility::Collapsed;
}

void SNavigationDisclosure::SetExpanded(bool bExpanded)
{
	const FExpandableAreaStyle& Style = FAppStyle::Get().GetWidgetStyle<FExpandableAreaStyle>("ExpandableArea");
	Body->SetVisibility(bExpanded ? EVisibility::Visible : EVisibility::Collapsed);
	Arrow->SetImage(bExpanded ? &Style.ExpandedImage : &Style.CollapsedImage);
}

TSharedRef<SWidget> SNavigationViewportOverlay::MakeShowMenu()
{
	using namespace UE::Navigation::Rewind;
	FMenuBuilder Menu(false, nullptr);
	const FText Labels[] = {LOCTEXT("Dirty", "Dirty sources"), LOCTEXT("Waiting", "Waiting"),
		LOCTEXT("Running", "Rebuilding"), LOCTEXT("Rebuilt", "Rebuilt"), LOCTEXT("Polygons", "Polygons")};
	const FColor Colors[] = {FColor::White, QueuedTileColor, RunningTileColor, RebuiltTileColor, RecastMeshColor};
	const int32 Order[] = {4, 0, 1, 2, 3};
	Menu.AddMenuEntry(LOCTEXT("ShowNavigation", "Show navigation"),
		LOCTEXT("ShowNavigationTip", "Turns all Navigation Insights drawing in the viewport on or off. The selected pathfind is kept."),
		FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([]()
			{
				UNavigationRewindSettings* const Settings = GetMutableDefault<UNavigationRewindSettings>();
				Settings->bShowNavigation = !Settings->bShowNavigation;
				FPropertyChangedEvent Changed(FindFProperty<FProperty>(UNavigationRewindSettings::StaticClass(),
					GET_MEMBER_NAME_CHECKED(UNavigationRewindSettings, bShowNavigation)));
				Settings->PostEditChangeProperty(Changed);
			}), FCanExecuteAction(), FIsActionChecked::CreateLambda([]()
			{
				return GetDefault<UNavigationRewindSettings>()->bShowNavigation;
			})),
		NAME_None, EUserInterfaceActionType::ToggleButton);
	Menu.AddMenuSeparator();
	for (const int32 Index : Order)
	{
		if (Index == 0)
		{
			Menu.AddMenuSeparator();
			Menu.BeginSection("TileStates", LOCTEXT("TileStates", "Tile states"));
		}

		const int32 Mask = 1 << Index;
		FColor Color = Colors[Index];
		Color.A = 255;
		const FLinearColor KeyColor(Color);
		const FUIAction Action(FExecuteAction::CreateLambda([Mask]()
			{
				UNavigationRewindSettings* const Settings = GetMutableDefault<UNavigationRewindSettings>();
				Settings->Overlays ^= Mask;
				FPropertyChangedEvent Changed(FindFProperty<FProperty>(UNavigationRewindSettings::StaticClass(),
					GET_MEMBER_NAME_CHECKED(UNavigationRewindSettings, Overlays)));
				Settings->PostEditChangeProperty(Changed);
			}), FCanExecuteAction(), FIsActionChecked::CreateLambda([Mask]()
			{
				return (GetDefault<UNavigationRewindSettings>()->Overlays & Mask) != 0;
			}));
		Menu.AddMenuEntry(Action,
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SBox).WidthOverride(10.f).HeightOverride(10.f)
				[
					SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor(KeyColor).Padding(1.f)
					[
						SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).Padding(0.f)
						.BorderBackgroundColor(Index == 0 ? FLinearColor(0.08f, 0.08f, 0.08f) : KeyColor)
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(STextBlock).Text(Labels[Index])],
			NAME_None, FText(), EUserInterfaceActionType::ToggleButton);
	}

	Menu.EndSection();

	return Menu.MakeWidget();
}

FText SNavigationViewportOverlay::GetShowLabel() const
{
	return LOCTEXT("Show", "Show");
}

bool SNavigationViewportOverlay::IsLiveRecording() const
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const TSharedPtr<UE::TraceBasedDebuggers::FSessionInfo> Session = Debugger ?
		Debugger->GetSelectedDebugSessionInfo() : nullptr;

	return Session && IsCurrentSession() && Session->IsRecording(UE::RewindDebugger::DebuggerGuid);
}

bool SNavigationViewportOverlay::IsRecordingPolygons()
{
	const FNavigationPolygonControlStatus Status = FNavigationRecordingControl::GetStatus();
	return Status.bConfirmed && Status.bEnabled;
}

FSlateColor SNavigationViewportOverlay::GetRecordingDotColor() const
{
	return IsRecordingPolygons() ? UE::Navigation::Rewind::RecordingDotColor : UE::Navigation::Rewind::IdleRecordingDotColor;
}

SNavigationViewportOverlay::~SNavigationViewportOverlay()
{
	Deactivate();
}

void SNavigationViewportOverlay::Deactivate()
{
	PickCache = {};
	CursorStateCache = {};
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.ClearPreview(View.HoveredItem, this);
	View.ClearPreview(ViewportPreview, &ViewportPreview);
	if (!InputProcessor)
	{
		return;
	}
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
	}
	InputProcessor.Reset();
	bPinMouseDownEligible = false;
	PinMouseDown = FPinInputSnapshot();
	ClearHover();
}

void SNavigationViewportOverlay::BeginCardInput(const FPointerEvent& Event)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const TSharedPtr<SLevelViewport> Host = Viewport.Pin();
	FViewport* const ActiveViewport = Host ? Host->GetActiveViewport() : nullptr;
	const TSharedPtr<SViewport> Widget = Host ? Host->GetViewportWidget().Pin() : nullptr;
	bool bPicked = false;
	// Hidden drawing must not be pickable; the tick stops hover picking under the same switch.
	if (Debugger && Host && ActiveViewport && Widget && IsCurrentSession()
		&& GetDefault<UNavigationRewindSettings>()->bShowNavigation)
	{
		bool bPlayerView = false;
		const ULocalPlayer* const Player = UE::Navigation::Rewind::GetPlayViewPlayer(*Host, *ActiveViewport,
			FVector2D(ActiveViewport->GetMouseX(), ActiveViewport->GetMouseY()), bPlayerView);
		const APlayerController* const Controller = Player ? Player->GetPlayerController(nullptr) : nullptr;
		bHoverMouseCaptured = ActiveViewport->HasMouseCapture();
		bHoverCursorVisible = Controller ? Controller->ShouldShowMouseCursor() : ActiveViewport->IsCursorVisible();
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D LocalSize(Geometry.GetLocalSize());
		const FIntPoint Size = ActiveViewport->GetSizeXY();
		const FVector2D Local(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		if (LocalSize.X > 0. && LocalSize.Y > 0.
			&& IsPinInputOverViewport(Event, bHoverMouseCaptured && !bHoverCursorVisible))
		{
			const FIntPoint Position(FMath::RoundToInt(Local.X * Size.X / LocalSize.X),
				FMath::RoundToInt(Local.Y * Size.Y / LocalSize.Y));
			const FNavigationHoverPointer Pointer = GetHoverPointer(bHoverMouseCaptured, bHoverCursorVisible, Size, Position);
			bHoverCrosshair = Pointer.bCrosshair;
			const FNavigationCursorState& State = CursorStateCache.ReadAt(Model->StateModel,
				Model->GetSessionGeneration(), Debugger->GetScrubTime(), 1.);
			bPicked = UpdatePointerPick(*Host, *ActiveViewport, Pointer, State);
		}
	}
	const TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedTrack = Debugger ? Debugger->GetSelectedTrack() : nullptr;
	bPinMouseDownEligible = bPicked && IsHoverCurrent()
		&& (PathfindingHover.bHit || Model->IsNavigationTrackSelected(SelectedTrack.Get())) && (bHoverCrosshair
		|| GetTickSpaceGeometry().IsUnderLocation(Event.GetScreenSpacePosition()));
	bPinMouseDownOverViewport = bPinMouseDownEligible && (bHoverCrosshair || !bHoverMouseCaptured)
		&& IsPinInputOverViewport(Event, bHoverCrosshair);
	PinMouseDown = FPinInputSnapshot();
	if (bPinMouseDownEligible && Debugger)
	{
		PinMouseDown.Hit = HoverCandidate;
		PinMouseDown.PathfindingHit = PathfindingHover;
		PinMouseDown.PathfindingData = PathfindingHoverData;
		PinMouseDown.Pick = HoverPick;
		PinMouseDown.Pointer = HoverPointer;
		PinMouseDown.RayOrigin = HoverRayOrigin;
		PinMouseDown.RayDirection = HoverRayDirection;
		PinMouseDown.ViewportSize = HoverViewportSize;
		PinMouseDown.ScreenPosition = Event.GetScreenSpacePosition();
		PinMouseDown.Geometry = GetTickSpaceGeometry();
		PinMouseDown.bCrosshair = bHoverCrosshair;
		PinMouseDown.bPlayerView = bHoverPlayerView;
		PinMouseDown.Generation = Model->GetSessionGeneration();
		PinMouseDown.WorldId = Model->SelectedWorldId;
		PinMouseDown.SelectedTrackObjectId = SelectedTrack ? SelectedTrack->GetUObjectId() : 0;
		PinMouseDown.Selection = Model->SelectedObjectId;
		PinMouseDown.World = Debugger->GetWorldToVisualize();
		PinMouseDown.Polygons = HoverPolygons;
	}
}

bool SNavigationViewportOverlay::IsPinInputOverViewport(const FPointerEvent& Event, bool bCrosshair) const
{
	FSlateApplication& SlateApp = FSlateApplication::Get();
	const TSharedPtr<SLevelViewport> Host = Viewport.Pin();
	const TSharedPtr<SViewport> ViewportWidget = Host ? Host->GetViewportWidget().Pin() : nullptr;
	if (!ViewportWidget)
	{
		return false;
	}

	// A captured, hidden cursor aims through the viewport center, not the parked OS cursor.
	if (bCrosshair)
	{
		const TSharedPtr<const FSlateUser> CursorUser = SlateApp.GetCursorUser();
		const TSharedPtr<SWidget> Captor = CursorUser ? CursorUser->GetCursorCaptor() : nullptr;

		return !SlateApp.AnyMenusVisible() && Captor == ViewportWidget;
	}

	if (IsCardUnderCursor())
	{
		return false;
	}

	const FWidgetPath Path = SlateApp.LocateWindowUnderMouse(
		Event.GetScreenSpacePosition(), SlateApp.GetInteractiveTopLevelWindows(), true);

	return Path.IsValid() && Path.GetLastWidget() == ViewportWidget;
}

bool SNavigationViewportOverlay::IsPinSnapshotCurrent() const
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger)
	{
		return false;
	}

	const TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedTrack = Debugger->GetSelectedTrack();
	const UWorld* const World = PinMouseDown.World.Get();
	const FNavigationHoverHit& Hit = PinMouseDown.Hit;
	if (!IsCurrentSession() || PinMouseDown.Generation != Model->GetSessionGeneration()
		|| PinMouseDown.WorldId != Model->SelectedWorldId || PinMouseDown.Selection != Model->SelectedObjectId
		|| !World || World->bIsTearingDown || World != Debugger->GetWorldToVisualize()
		|| PinMouseDown.SelectedTrackObjectId != (SelectedTrack ? SelectedTrack->GetUObjectId() : 0))
	{
		return false;
	}

	if (PinMouseDown.PathfindingHit.bHit)
	{
		FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
		const TSharedPtr<const FNavigationPathfindingDrawData> Data =
			View.GetDrawData(Model->SelectedWorldId, Settings->DrawZOffset);
		return Data && PinMouseDown.PathfindingData && Data->HasSamePickGeometry(*PinMouseDown.PathfindingData)
			&& View.SelectedQuery == PinMouseDown.PathfindingHit.Target.Query;
	}

	if (!Model->IsNavigationTrackSelected(SelectedTrack.Get()) || !Model->IsMeshEligible(Hit.NavDataId))
	{
		return false;
	}

	FNavigationCursorState State;
	Model->StateModel.ReadAt(Debugger->GetScrubTime(), 1., State);
	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(Hit.NavDataId);
	const FNavigationCursorTile* const Tile = Mesh ? Mesh->Tiles.Find(Hit.Tile) : nullptr;
	if (!Mesh || Mesh->bRemoved || !Tile)
	{
		return false;
	}

	if (Hit.PolygonIndex == INDEX_NONE && Hit.LinkIndex == INDEX_NONE)
	{
		return true;
	}

	// Polygon and link indices belong to the payload the hover tested, even if new data arrived during the press.
	const FNavigationTilePolygons* const Polygons = Tile->HasCurrentPolygons() ? Tile->Polygons.Get() : nullptr;
	return Polygons && Tile->Polygons == PinMouseDown.Polygons && Mesh->IsTileGeometryVisible(Hit.Tile)
		&& (Hit.PolygonIndex == INDEX_NONE || Polygons->Areas.IsValidIndex(Hit.PolygonIndex))
		&& (Hit.LinkIndex == INDEX_NONE || Polygons->Links.IsValidIndex(Hit.LinkIndex));
}

void SNavigationViewportOverlay::HandleCardInput(const FPointerEvent& Event, bool bDragged)
{
	if (!bPinMouseDownEligible)
	{
		return;
	}

	bPinMouseDownEligible = false;
	const char* Reason = nullptr;
	if (bDragged)
	{
		Reason = "drag";
	}
	else if (!bPinMouseDownOverViewport || !IsPinInputOverViewport(Event, PinMouseDown.bCrosshair))
	{
		Reason = "widget";
	}
	else if ((!PinMouseDown.PathfindingHit.bHit && PinMouseDown.Hit.NavDataId == 0) || !IsPinSnapshotCurrent())
	{
		Reason = "no_hit";
	}

	if (Reason)
	{
		UE_LOGF(LogNavigationRewind, Verbose, "NavigationPinSkipped reason=%s", Reason);
		PinMouseDown = FPinInputSnapshot();

		return;
	}

	if (PinMouseDown.PathfindingHit.bHit)
	{
		TArray<FNavigationPathfindingTarget> Roles;
		if (PinMouseDown.PathfindingData)
		{
			for (const FNavigationPathfindingDrawPoint& Marker : PinMouseDown.PathfindingData->Points)
			{
				if (!Marker.bMerged && Marker.Target == PinMouseDown.PathfindingHit.Target)
				{
					Roles = Marker.Roles;
					break;
				}
			}
		}

		if (Roles.Num() > 1)
		{
			FMenuBuilder Menu(true, nullptr);
			const FNavigationPathfindingViewModel::FQueryPtr Query = Model->GetPathfindingViewModel().FindQuery(Roles[0].Query);
			for (const FNavigationPathfindingTarget& Role : Roles)
			{
				Menu.AddMenuEntry(UE::Navigation::Rewind::GetPathfindingItemTitle(Role, Query ? Query->GetPointCount() : 0),
					FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SNavigationViewportOverlay::InspectPathfindingRole, Role)));
			}

			FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), Menu.MakeWidget(), Event.GetScreenSpacePosition(),
				FPopupTransitionEffect::ContextMenu);
		}
		else
		{
			InspectPathfindingRole(PinMouseDown.PathfindingHit.Target);
		}
	}
	else
	{
		LogPin();
		SelectItem(PinMouseDown.Hit);
	}
	PinMouseDown = FPinInputSnapshot();
	PublishHighlight();
}

void SNavigationViewportOverlay::LogPin() const
{
	if (!UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
	{
		return;
	}

	const FPinInputSnapshot& Snapshot = PinMouseDown;
	const FGeometry& Geometry = Snapshot.Geometry;
	const FVector2D Local(Geometry.AbsoluteToLocal(Snapshot.ScreenPosition));
	const FVector2D GeometrySize(Geometry.GetLocalSize());
	const FVector2D ClickPixel = GeometrySize.X > 0. && GeometrySize.Y > 0. ?
		Local * FVector2D(Snapshot.ViewportSize) / GeometrySize : Local;
	const FNavigationHoverHit& Hit = Snapshot.Hit;
	const FNavigationHoverHit& RunnerUp = Snapshot.Pick.RunnerUp;
	UE_LOGF(LogNavigationRewind, Verbose,
		"NavigationPin click_screen=(%.1f,%.1f) click_local=(%.1f,%.1f) click_viewport_px=(%.1f,%.1f) hover_viewport_px=(%.1f,%.1f) "
		"click_minus_hover_px=%.2f crosshair=%d player_view=%d viewport_size=(%d,%d) geometry_size=(%.1f,%.1f) dpi_scale=%.3f "
		"ray_origin=(%.1f,%.1f,%.1f) ray_direction=(%.4f,%.4f,%.4f) "
		"hit_tile=(%d,%d,%d) hit_polygon=%d hit_link=%d hit_pixels=%.2f runner_up_tile=(%d,%d,%d) runner_up_link=%d runner_up_pixels=%.2f",
		Snapshot.ScreenPosition.X, Snapshot.ScreenPosition.Y, Local.X, Local.Y, ClickPixel.X, ClickPixel.Y,
		Snapshot.Pointer.X, Snapshot.Pointer.Y, FVector2D::Distance(ClickPixel, Snapshot.Pointer), Snapshot.bCrosshair, Snapshot.bPlayerView,
		Snapshot.ViewportSize.X, Snapshot.ViewportSize.Y, GeometrySize.X, GeometrySize.Y,
		Geometry.GetAccumulatedLayoutTransform().GetScale(),
		Snapshot.RayOrigin.X, Snapshot.RayOrigin.Y, Snapshot.RayOrigin.Z,
		Snapshot.RayDirection.X, Snapshot.RayDirection.Y, Snapshot.RayDirection.Z,
		Hit.Tile.X, Hit.Tile.Y, Hit.Tile.Layer, Hit.PolygonIndex, Hit.LinkIndex,
		Hit.LinkIndex != INDEX_NONE ? Snapshot.Pick.BestPixels : -1.,
		RunnerUp.Tile.X, RunnerUp.Tile.Y, RunnerUp.Tile.Layer, RunnerUp.LinkIndex,
		RunnerUp.LinkIndex != INDEX_NONE ? Snapshot.Pick.RunnerUpPixels : -1.);
}

void SNavigationViewportOverlay::SelectItem(const FNavigationHoverHit& Hit)
{
	Model->GetPathfindingViewModel().bQueryDetails = false;
	SelectHit(Hit);
	PublishHighlight();
}

void SNavigationViewportOverlay::ClearSelectedItem()
{
	bItemSelected = false;
	if (bPathfindingGeometryCard)
	{
		Model->GetPathfindingViewModel().bQueryDetails = false;
		bPathfindingGeometryCard = false;
		ClearHover();
	}

	PublishHighlight();
}

void SNavigationViewportOverlay::SelectHit(const FNavigationHoverHit& Hit)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger)
	{
		return;
	}
	FNavigationCursorState State;
	Model->StateModel.ReadAt(Debugger->GetScrubTime(), 1., State);
	SelectHitAt(Hit, State);
}

void SNavigationViewportOverlay::SelectHitAt(const FNavigationHoverHit& Hit, const FNavigationCursorState& State)
{
	FNavigationPathfindingViewModel& Pathfind = Model->GetPathfindingViewModel();
	Pathfind.bQueryDetails = false;
	bPathfindingGeometryCard = false;
	const FNavigationPathfindingViewModel::FQueryPtr Query = Pathfind.FindQuery(Pathfind.SelectedQuery);
	const bool bQueryMesh = Query && Pathfind.ResolveNavmesh(*Query) == Hit.NavDataId;
	if (bQueryMesh)
	{
		PolygonTab = ECardTab::Pathfind;
		LinkTab = ECardTab::Pathfind;
	}
	LastHit = Hit;
	bItemSelected = true;
	bHasHit = true;
	CardKey.Revision = MAX_uint64;
	CardContentKey = 0;
	// A pathfind corridor polygon comes from a path-tile snapshot that can lie outside every viewer window.
	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(Hit.NavDataId);
	const FNavigationCursorTile* const Tile = Mesh ? Mesh->Tiles.Find(Hit.Tile) : nullptr;
	const FNavigationTilePolygons* const Polygons = Tile && Tile->HasCurrentPolygons() && Mesh->IsTileGeometryVisible(Hit.Tile) ?
		Tile->Polygons.Get() : nullptr;
	const bool bPolygonShape = Polygons && Polygons->Areas.IsValidIndex(Hit.PolygonIndex);
	SelectedLink = {};
	if (Polygons && Polygons->Links.IsValidIndex(Hit.LinkIndex))
	{
		SelectedLink = Polygons->Links[Hit.LinkIndex];
	}

	if (bQueryMesh)
	{
		const bool bLinkShape = Hit.LinkIndex != INDEX_NONE;
		const ENavigationPathfindingTargetKind Kind = bLinkShape ? ENavigationPathfindingTargetKind::Link : bPolygonShape ?
			ENavigationPathfindingTargetKind::Polygon : ENavigationPathfindingTargetKind::Query;
		FNavigationPathfindingTarget Target{Pathfind.SelectedQuery, Kind,
			bLinkShape ? SelectedLink.Id : bPolygonShape ? Polygons->PolyRefBase + Hit.PolygonIndex : 0};
		if (Kind == ENavigationPathfindingTargetKind::Link)
		{
			Target.SetLinkInstance(SelectedLink);
		}

		Pathfind.InspectItem(Target);
		Pathfind.bQueryDetails = false;
	}
}

void SNavigationViewportOverlay::RefreshSelectedLink(const FNavigationCursorState& State)
{
	if (LastHit.LinkIndex == INDEX_NONE)
	{
		return;
	}

	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(LastHit.NavDataId);
	const FNavigationCursorTile* const Tile = Mesh ? Mesh->Tiles.Find(LastHit.Tile) : nullptr;
	const FNavigationTilePolygons* const Polygons = Tile && Tile->HasCurrentPolygons() && Mesh->IsTileGeometryVisible(LastHit.Tile) ?
		Tile->Polygons.Get() : nullptr;
	// Endpoints distinguish multiple ends sharing a link actor id; the id also tolerates moved endpoints.
	const int32 LinkIndex = Polygons ? UE::Navigation::Rewind::FindSelectedLink(*Polygons, SelectedLink) : INDEX_NONE;
	if (LinkIndex != INDEX_NONE)
	{
		LastHit.LinkIndex = LinkIndex;
	}
}

void SNavigationViewportOverlay::PublishHighlight()
{
	const FNavigationHoverHit& Pointer = RowHover.NavDataId != 0 ? RowHover : HoverCandidate;
	const bool bHasHighlight = bHasHit || bItemSelected || Pointer.NavDataId != 0;
	if (!bHasHighlight && Model->ViewportHighlightOwner != this)
	{
		return;
	}
	Model->ViewportHighlightOwner = bHasHighlight ? this : nullptr;
	// A selected polygon keeps its own index, so only that polygon is highlighted; only a selected tile, which has no
	// polygon index, highlights the whole tile.
	Model->HoveredLink = bHasHit && LastHit.LinkIndex != INDEX_NONE ?
		FNavigationLinkKey{LastHit.NavDataId, LastHit.Tile, LastHit.LinkIndex} : FNavigationLinkKey();
	Model->HoveredPolygon = bHasHit && LastHit.LinkIndex == INDEX_NONE && (bItemSelected || LastHit.PolygonIndex != INDEX_NONE) ?
		FNavigationPolygonKey{LastHit.NavDataId, LastHit.Tile, LastHit.PolygonIndex} : FNavigationPolygonKey();
	Model->PointerLink = (bItemSelected || RowHover.NavDataId != 0) && Pointer.LinkIndex != INDEX_NONE ?
		FNavigationLinkKey{Pointer.NavDataId, Pointer.Tile, Pointer.LinkIndex} : FNavigationLinkKey();
	Model->PointerPolygon = (bItemSelected || RowHover.NavDataId != 0) && Pointer.PolygonIndex != INDEX_NONE ?
		FNavigationPolygonKey{Pointer.NavDataId, Pointer.Tile, Pointer.PolygonIndex} : FNavigationPolygonKey();
	Model->bHoverPinned = bItemSelected;
}

void SNavigationViewportOverlay::CollectDiagnostics(
	bool bDiagnosticsEnabled, TArray<FString>& OutLines) const
{
	if (!bDiagnosticsEnabled)
	{
		return;
	}

	constexpr int32 ParentLimit = 64;
	CollectPathfindingWidgetDiagnostics(OutLines);
	const TSharedPtr<SLevelViewport> Host = Viewport.Pin();
	TSharedPtr<SWidget> Parent = GetParentWidget();
	int32 ParentCount = 0;
	bool bAttached = false;
	while (Parent && ParentCount < ParentLimit)
	{
		++ParentCount;
		if (Parent.Get() == Host.Get())
		{
			bAttached = true;
			break;
		}

		Parent = Parent->GetParentWidget();
	}

	const FString Heading = NavigationHeading ? NavigationHeading->GetText().ToString() : FString();
	const FString WorldLabelText = WorldLabel ? WorldLabel->GetText().ToString().Left(512) : FString();
	const FString Hint = WorldHint ? WorldHint->GetText().ToString().Left(2048) : FString();
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportWorld label_valid=%d label=\"%s\" hint=\"%s\" generation=%llu world=%llu folded_notice=\"\""),
		WorldLabel.IsValid(), *WorldLabelText, *Hint, Model->GetSessionGeneration(), Model->GetWorldSelection().WorldId));
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportWidget instantiated=1 viewport_valid=%d attached=%d ")
		TEXT("ancestry_limit_reached=%d heading=\"%s\" controls=%d"),
		Host.IsValid(), bAttached, !bAttached && Parent.IsValid() && ParentCount == ParentLimit,
		*Heading, ShowControlCount));
	const FNavigationPolygonControlStatus Recording = FNavigationRecordingControl::GetStatus();
	const bool bRecordVisible = RecordButton && RecordButton->GetVisibility().IsVisible();
	const bool bDotOn = RecordDot && RecordDot->GetColorAndOpacity().GetSpecifiedColor()
		== UE::Navigation::Rewind::RecordingDotColor;
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportRecord button_valid=%d visible=%d dot_valid=%d dot=%s desired=%d pending=%d"),
		RecordButton.IsValid(), bRecordVisible, RecordDot.IsValid(), bDotOn ? TEXT("red") : TEXT("grey"),
		Recording.bDesiredEnabled, Recording.bPending || Recording.State == ENavigationPolygonControlState::Pending));
	const FString DropdownText = ShowDropdownLabel ? ShowDropdownLabel->GetText().ToString() : FString();
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportShowMenu button_valid=%d label_valid=%d text=\"%s\""),
		ShowDropdown.IsValid(), ShowDropdownLabel.IsValid(), *DropdownText));
	const int32 Overlays = GetDefault<UNavigationRewindSettings>()->Overlays;
	static const TCHAR* const OverlayNames[] = {TEXT("dirty"), TEXT("waiting"), TEXT("rebuilding"),
		TEXT("rebuilt"), TEXT("polygons")};
	for (int32 Index = 0; Index < ShowControlCount; ++Index)
	{
		OutLines.Add(FString::Printf(
			TEXT("NavigationViewportShow index=%d mask=%d name=%s checked=%d"),
			Index, 1 << Index, OverlayNames[Index], (Overlays & (1 << Index)) != 0));
	}

	static const TCHAR* const TabNames[] = {TEXT("link"), TEXT("polygon"), TEXT("connections"), TEXT("tile"),
		TEXT("dirty"), TEXT("issues"), TEXT("pathfind"), TEXT("endpoints"), TEXT("path"), TEXT("repath")};
	static_assert(UE_ARRAY_COUNT(TabNames) == static_cast<int32>(ECardTab::Count));
	const bool bShown = IsCardShown();
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportHover ray=%s camera=%s captured=%d cursor_visible=%d cursor_from=%s hit=%d navdata=%llu ")
		TEXT("tile=%d,%d,%d polygon=%d link=%d point=%.0f,%.0f,%.0f"),
		bHoverCrosshair ? TEXT("crosshair") : TEXT("mouse"), bHoverPlayerView ? TEXT("player") : TEXT("level_editor"),
		bHoverMouseCaptured, bHoverCursorVisible, bHoverCursorFromPlayer ? TEXT("player_controller") : TEXT("viewport"), bShown,
		LastHit.NavDataId, LastHit.Tile.X, LastHit.Tile.Y, LastHit.Tile.Layer, LastHit.PolygonIndex, LastHit.LinkIndex,
		HoverPoint.X, HoverPoint.Y, HoverPoint.Z));
	const TSharedPtr<const FSlateUser> CursorUser = FSlateApplication::Get().GetCursorUser();
	const TSharedPtr<const SWidget> Captor = CursorUser ? CursorUser->GetCursorCaptor() : nullptr;
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportInput captor=\"%s\" captor_created=\"%s\" card_capture=%d card_under_cursor=%d card_hovered=%d"),
		Captor ? *Captor->GetTypeAsString() : TEXT("none"), Captor ? *Captor->GetReadableLocation() : TEXT(""),
		HoldsCardCapture(), IsCardUnderCursor(), Inspector->IsHovered()));
	OutLines.Add(FString::Printf(
		TEXT("NavigationViewportCard shown=%d link_card=%d title=\"%s\" tab=%s width=%.0f dirty_rows=%d issue_rows=%d builds=%d"),
		bShown, bLinkCard, *Title.ToString(), TabNames[static_cast<int32>(GetSelectedTab())],
		UE::Navigation::Rewind::GetCardWidth(ViewportWidth), CardSources.Num(), CardIssueTargets.Num(), CardBuilds));
}

void SNavigationViewportOverlay::CollectPathfindingWidgetDiagnostics(TArray<FString>& OutLines) const
{
	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FGeometry Bounds = Inspector->GetTickSpaceGeometry();
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindCard title=\"%s\" owner=\"%s\" card_builds=%d"),
		*Title.ToString(), *GetPathfindingOwnerText().ToString(), CardBuilds));
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindWidgets mode=%s pathfind=%llu item_pin=%d has_hit=%d tab=%d pathfind_visible=%d rows=%d card_x=%.1f card_y=%.1f width=%.1f height=%.1f"),
		View.bQueryDetails ? TEXT("pathfind") : TEXT("item"), View.SelectedQuery.QueryId, bItemSelected, bHasHit,
		static_cast<int32>(GetSelectedTab()), bTabVisible[static_cast<int32>(ECardTab::Pathfind)],
		TabPanels[static_cast<int32>(ECardTab::Pathfind)]->NumSlots(), Bounds.GetAbsolutePosition().X, Bounds.GetAbsolutePosition().Y,
		Bounds.GetLocalSize().X, Bounds.GetLocalSize().Y));
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindConnections visible=%d rows=%d selected_kind=%d hover_kind=%d"),
		bTabVisible[static_cast<int32>(ECardTab::Connections)],
		TabPanels[static_cast<int32>(ECardTab::Connections)]->NumSlots(),
		static_cast<int32>(View.SelectedItem.Kind), static_cast<int32>(View.HoveredItem.Kind)));
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindPick hit=%d pathfind=%llu kind=%d index=%d item_id=%llu pixels=%.3f depth=%.3f candidates=%d competing_kind=%d competing_index=%d competing_id=%llu snapshot_hit=%d snapshot_query=%llu"),
		PathfindingHover.bHit, PathfindingHover.Target.Query.QueryId, static_cast<int32>(PathfindingHover.Target.Kind),
		PathfindingHover.Target.Index, PathfindingHover.Target.ItemId,
		PathfindingHover.bHit ? PathfindingHover.Pixels : -1., PathfindingHover.bHit ? PathfindingHover.Distance : -1.,
		PathfindingHover.Candidates, static_cast<int32>(PathfindingHover.CompetingTarget.Kind),
		PathfindingHover.CompetingTarget.Index, PathfindingHover.CompetingTarget.ItemId,
		PinMouseDown.PathfindingHit.bHit, PinMouseDown.PathfindingHit.Target.Query.QueryId));
}

EVisibility SNavigationViewportOverlay::GetSelectedPathfindStripVisibility() const
{
	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	return View.SelectedQuery.QueryId && (!View.bQueryDetails || bPathfindingGeometryCard) ?
		EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

FReply SNavigationViewportOverlay::DeselectPathfind()
{
	Model->GetPathfindingViewModel().ClearSelectedQuery();
	CardKey.Revision = MAX_uint64;
	CardContentKey = 0;
	return FReply::Handled();
}

void SNavigationViewportOverlay::ShowQueryDetails()
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	View.InspectItem({View.SelectedQuery});
	PathfindingCardRevision = MAX_uint64;
	UpdatePathfindInspector();
}

void SNavigationViewportOverlay::ShowPathfindingTarget(FNavigationPathfindingTarget Target, ECardTab Tab)
{
	if (Tab == ECardTab::Link && Target.Kind == ENavigationPathfindingTargetKind::Segment)
	{
		FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(Target.Query);
		UE::Navigation::FPathfindingPoint Point;
		UE::Navigation::FPathfindingPoint NextPoint;
		if (Query && UE::Navigation::ReadPathfindingPoint(*Query, Target.Index, Point)
			&& UE::Navigation::ReadPathfindingPoint(*Query, Target.Index + 1, NextPoint))
		{
			const TSharedRef<FNavigationPathfindingDrawData> Data = FNavigationPathfindingDrawData::Build(*Model, Target.Query, 0.);
			int32 Match = INDEX_NONE;
			int32 Matches = 0;
			for (int32 Index = 0; Index < Data->Links.Num(); ++Index)
			{
				if ((Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink()) && FNavigationPathfindingDrawData::IsLinkTraversal(
					Data->Links[Index], Point.Link, Point.Location, NextPoint.Location))
				{
					Match = Index;
					++Matches;
				}
			}

			if (Matches == 1)
			{
				const int32 Traversal = Target.Index;
				Target = {Target.Query, ENavigationPathfindingTargetKind::Link, Point.Link, Match};
				Target.TraversalPointIndex = Traversal;
				Target.SetLinkInstance(Data->Links[Match]);
			}
		}
	}

	InspectPathfindingRole(Target);
	if (static_cast<int32>(Tab) < CardTabCount && bTabVisible[static_cast<int32>(Tab)])
	{
		(bLinkCard ? LinkTab : PolygonTab) = Tab;
	}
}

void SNavigationViewportOverlay::InspectPathfindingRole(FNavigationPathfindingTarget Target)
{
	if (Model->GetPathfindingViewModel().InspectItem(Target))
	{
		UpdatePathfindInspector();
	}
}

FText SNavigationViewportOverlay::GetPathfindingOwnerText() const
{
	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	return Query ? View.GetOwnerLabel(Query->OwnerId, View.ResolveWorld(*Query)) : FText::GetEmpty();
}

TSharedRef<SWidget> SNavigationViewportOverlay::MakePathfindingOwnerLink(TAttribute<EVisibility> Visibility)
{
	return SNew(SButton).ButtonStyle(FAppStyle::Get(), "NoBorder").ContentPadding(0.f)
		.Cursor(EMouseCursor::Hand)
		.Visibility(Visibility)
		.ToolTipText_Lambda([this]()
		{
			const FText Hint = CanOpenPathfindingOwner() ?
				LOCTEXT("OwnerLinkTip", "Select this object in the Rewind Debugger and list only its pathfinds.") :
				LOCTEXT("OwnerLinkNoObject", "This object is not in the recording, so it cannot be selected. Its pathfinds are still listed.");
			return FText::Format(LOCTEXT("OwnerLinkToolTip", "{0}\n{1}"), GetPathfindingIdentityToolTip(), Hint);
		})
		.OnClicked(this, &SNavigationViewportOverlay::OpenPathfindingOwner)
		[
			SNew(STextBlock).Text(this, &SNavigationViewportOverlay::GetPathfindingOwnerText)
			.ColorAndOpacity(FLinearColor(0.45f, 0.7f, 1.f)).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
		];
}

bool SNavigationViewportOverlay::CanOpenPathfindingOwner() const
{
	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	return Query && SNavigationPathfindingBrowser::CanOpenOwnerObject(*Model, Query->OwnerId, Model->GetSessionGeneration());
}

FReply SNavigationViewportOverlay::OpenPathfindingOwner()
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	if (Query && !SNavigationPathfindingBrowser::OpenOwnerObject(*Model, Query->OwnerId, Model->GetSessionGeneration()))
	{
		// An owner without an object in the trace can still filter the list.
		View.FocusOwner(Model->GetSessionGeneration(), Query->OwnerId);
	}

	return FReply::Handled();
}

FText SNavigationViewportOverlay::GetPathfindingIdentityToolTip() const
{
	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	return Query ? View.GetIdentityToolTip(*Query) : FText::GetEmpty();
}

FReply SNavigationViewportOverlay::FocusPathfindingItem()
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	const FBox Bounds = View.GetItemBounds(View.SelectedItem);
	if (Query && Bounds.IsValid && FNavigationObjectResolver::CanFocusCamera())
	{
		FNavigationObjectResolver::Focus(Query->RecordingTime, Bounds, View.ResolveWorld(*Query));
	}

	return FReply::Handled();
}

void SNavigationViewportOverlay::UpdatePathfindInspector(TOptional<double> CursorTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_PathfindInspector);
	UE::Navigation::Rewind::Perf::FScope PerfScope(UE::Navigation::Rewind::Perf::ESlot::PathfindInspector);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	if (!View.bQueryDetails || HoldsCardCapture())
	{
		return;
	}

	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const double Time = CursorTime.Get(Debugger ? Debugger->GetScrubTime() : DBL_MAX);
	const bool bEvidenceCurrent = Time >= PathfindingEvidenceBegin && Time < PathfindingEvidenceEnd;
	const bool bCardCurrent = PathfindingCardRevision == View.SelectionRevision
		&& (PathfindingInspectorTime == Time || bEvidenceCurrent) && PathfindingInspectorWorldId == Model->SelectedWorldId;
	if (bCardCurrent && PathfindingVerifiedModelRevision == Model->Revision
		&& PathfindingVerifiedDirtyCacheRevision == View.DirtyCacheRevision
		&& (PathfindingModelRevision == Model->Revision || FPlatformTime::Seconds() < PathfindingRebuildDueTime))
	{
		return;
	}

	// While recording is live, the model revision changes every frame, so the evidence is re-read at a fixed rate.
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
	const bool bLive = Session && !Session->IsAnalysisComplete() && UE::Navigation::Rewind::GLiveCardRefreshSeconds > 0.f;
	if (bLive && bCardCurrent && FPlatformTime::Seconds() < PathfindingVerifyDueTime)
	{
		return;
	}

	PathfindingInspectorTime = Time;
	PathfindingInspectorWorldId = Model->SelectedWorldId;
	TArray<FNavigationPathfindingDirtyRelationship> Relationships;
	View.ReadQueryDirty(View.SelectedQuery, Time, Relationships);
	uint32 EvidenceKey = GetTypeHash(Relationships.Num());
	TArray<FNavigationPathfindingRepathRow> RepathRows;
	View.ReadRepathRows(View.SelectedQuery, Time, RepathRows);
	EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(RepathRows.Num()));
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	const TArray<TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>>* const Async = Query ?
		Model->PathfindingAsyncEvents.Find(Query->AsyncId) : nullptr;
	const bool bRecordedLater = Query && !FNavigationPathfindingViewModel::IsRecordingVisible(Query->RecordingTime, Time);
	EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(bRecordedLater));
	if (bRecordedLater)
	{
		EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(Time));
	}

	EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(Model->SelectedWorldId));
	double NextEvidenceTime = DBL_MAX;
	if (Async)
	{
		for (const TSharedPtr<const UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>& Event : *Async)
		{
			if (Event->RecordingTime <= Time)
			{
				EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(Event->RecordingTime));
			}
			else
			{
				NextEvidenceTime = FMath::Min(NextEvidenceTime, Event->RecordingTime);
			}
		}
	}
	if (Query)
	{
		TArray<FNavigationPathfindingIssue> Issues;
		View.ReadQueryIssues(Query->Id, Time, Issues);
		for (const FNavigationPathfindingIssue& Issue : Issues)
		{
			EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(static_cast<uint8>(Issue.Rule)));
			EvidenceKey = HashCombineFast(EvidenceKey, GetTypeHash(Issue.DetectionTime));
		}
	}

	// The key stays valid until the cursor passes the next recorded time that can change it.
	PathfindingEvidenceBegin = Time;
	PathfindingEvidenceEnd = Query && !bRecordedLater ?
		FMath::Min(NextEvidenceTime, View.GetNextEvidenceTime(View.SelectedQuery, Time)) : Time;
	PathfindingVerifyDueTime = FPlatformTime::Seconds() + UE::Navigation::Rewind::GLiveReadSeconds;
	if (PathfindingCardRevision == View.SelectionRevision && PathfindingEvidenceKey == EvidenceKey)
	{
		PathfindingVerifiedModelRevision = Model->Revision;
		PathfindingVerifiedDirtyCacheRevision = View.DirtyCacheRevision;
		if (PathfindingModelRevision == Model->Revision)
		{
			return;
		}

		// While recording, unrelated model changes arrive continuously; they refresh the card at a fixed rate.
		const float RefreshSeconds = UE::Navigation::Rewind::GLiveCardRefreshSeconds;
		if (bLive)
		{
			const double Now = FPlatformTime::Seconds();
			if (PathfindingRebuildDueTime < 0.)
			{
				// A rebuild that took long waits longer, so refreshing never takes more than about 1% of the time.
				PathfindingRebuildDueTime = Now + FMath::Max<double>(RefreshSeconds, PathfindingLastBuildSeconds * 100.);
			}

			if (Now < PathfindingRebuildDueTime)
			{
				return;
			}
		}
	}

	const double BuildStartTime = FPlatformTime::Seconds();
	// New evidence keeps arriving while recording is live. The card of the same selected pathfind then waits until the
	// last rebuild is far enough back, so evidence that changes every second still costs about 1% of the time.
	if (bLive && PathfindingCardRevision == View.SelectionRevision && PathfindingInspectorWorldId == Model->SelectedWorldId
		&& BuildStartTime < PathfindingLastBuildTime + PathfindingLastBuildSeconds * 100.)
	{
		return;
	}

	PathfindingVerifiedModelRevision = Model->Revision;
	PathfindingVerifiedDirtyCacheRevision = View.DirtyCacheRevision;

	PathfindingRebuildDueTime = -1.;
	PathfindingLastBuildTime = BuildStartTime;
	ON_SCOPE_EXIT
	{
		PathfindingLastBuildSeconds = FPlatformTime::Seconds() - BuildStartTime;
	};
	PathfindingEvidenceKey = EvidenceKey;
	PathfindingCardRevision = View.SelectionRevision;
	PathfindingModelRevision = Model->Revision;
	bPathfindingGeometryCard = false;
	HistoricalGeometryReason = FText::GetEmpty();
	const FNavigationPathfindingTarget Selected = View.SelectedItem;
	if (Query && !bRecordedLater
		&& (!Model->SelectedWorldId || View.ResolveWorld(*Query) == Model->SelectedWorldId)
		&& (Selected.Kind == ENavigationPathfindingTargetKind::Polygon ||
		Selected.Kind == ENavigationPathfindingTargetKind::Link))
	{
		const FHistoricalGeometryResult Geometry = UE::Navigation::Rewind::FindHistoricalGeometry(*Model, *Query, Selected);
		HistoricalGeometryReason = Geometry.Reason == EHistoricalGeometryReason::Found ?
			FText::GetEmpty() : UE::Navigation::Rewind::GetHistoricalGeometryReasonText(Geometry);
		if (Geometry.Reason == EHistoricalGeometryReason::Found)
		{
			FNavigationHoverHit Hit{Geometry.NavDataId, Geometry.Tile};
			Hit.PolygonIndex = Geometry.PolygonIndex;
			Hit.LinkIndex = Geometry.LinkIndex;
			SelectHitAt(Hit, Geometry.State);
			View.SelectedItem = Selected;
			View.bQueryDetails = true;
			bPathfindingGeometryCard = true;
			PathfindingCardRevision = View.SelectionRevision;
			UpdateInspector(Hit, Geometry.State);

			return;
		}
	}
	bLinkCard = false;
	Title = UE::Navigation::Rewind::GetPathfindingItemTitle(View.SelectedItem, Query ? Query->GetPointCount() : 0);
	if (Query && View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Segment)
	{
		Title = FText::Format(LOCTEXT("SegmentPositionTitle", "Path segment {0} of {1}"),
			FText::AsNumber(View.SelectedItem.Index + 1), FText::AsNumber(FMath::Max(0, Query->GetPointCount() - 1)));
	}
	NavmeshChip = FText::GetEmpty();
	AreaChip = FText::GetEmpty();
	StateWord = FText::GetEmpty();
	StateAge = FText::GetEmpty();
	IssueCount = 0;
	{
		FNavigationPathfindingViewModel& ConnectionView = Model->GetPathfindingViewModel();
		ConnectionView.ClearPreview(ConnectionView.HoveredItem, this);
		RowHover = FNavigationHoverHit();
	}
	for (int32 Index = 0; Index < CardTabCount; ++Index)
	{
		bTabVisible[Index] = Index == static_cast<int32>(ECardTab::Pathfind);
		TabPanels[Index]->ClearChildren();
		EngineDetailsPanels[Index].Reset();
	}

	HeaderActions->ClearChildren();
	TabLabels[static_cast<int32>(ECardTab::Pathfind)] = View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Query ?
		LOCTEXT("QueryTab", "Request") : View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Segment ?
		LOCTEXT("SegmentTab", "Segment") : View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Polygon ?
		LOCTEXT("PolygonTab", "Polygon") : View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Link ?
		LOCTEXT("LinkTab", "Link") : View.SelectedItem.Kind == ENavigationPathfindingTargetKind::DestinationGap ?
		LOCTEXT("GapTab", "Gap") : View.SelectedItem.Kind == ENavigationPathfindingTargetKind::StartExtent ||
		View.SelectedItem.Kind == ENavigationPathfindingTargetKind::EndExtent ? LOCTEXT("ExtentTab", "Extent") :
		View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Point && View.SelectedItem.Index > 0 &&
		Query && View.SelectedItem.Index + 1 < Query->GetPointCount() ? LOCTEXT("PointTab", "Point") :
		LOCTEXT("EndpointTab", "Endpoint");
	TabLabels[static_cast<int32>(ECardTab::Endpoints)] = LOCTEXT("EndpointsTab", "Endpoints");
	TabLabels[static_cast<int32>(ECardTab::Path)] = LOCTEXT("PathTab", "Path");
	TabLabels[static_cast<int32>(ECardTab::Repath)] = LOCTEXT("RepathTab", "Repath");
	FillPathfindTab(Time);
	if (Query)
	{
		FNavigationCursorState State;
		Model->StateModel.ReadAt(Query->RecordingTime, 1., State);
		const FNavigationCursorMesh* const RecordedMesh = State.Meshes.Find(View.ResolveNavmesh(*Query));
		const FNavigationCursorMesh EmptyMesh;
		const FNavigationCursorMesh& Mesh = RecordedMesh ? *RecordedMesh : EmptyMesh;
		TArray<FNavigationPathfindingSegment> Segments;
		Model->BuildPathfindingSegments(Query->Id, Segments);
		const TArray<FNavigationConnection> Connections = Mesh.GetConnections(View.SelectedItem, *Query, Segments);
		if (!Connections.IsEmpty())
		{
			FillConnectionsTab(Mesh, Connections);
		}
	}
	for (int32 Index = 0; Index < CardTabCount; ++Index)
	{
		bTabVisible[Index] = TabPanels[Index]->NumSlots() != 0;
	}

	if (!bTabVisible[static_cast<int32>(PolygonTab)])
	{
		PolygonTab = ECardTab::Pathfind;
	}

	++CardBuilds;
}

TSharedRef<SWidget> SNavigationViewportOverlay::MakePolygonRow(FNavigationPathfindingTarget Target,
	const FText& Label, const FText& ToolTip, const FText& SelectLabel, const TOptional<FBox>& FocusBounds)
{
	const TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text(Label).ToolTipText(ToolTip).WrapTextAt(GetCardWrapWidth(145.f))
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
		[
			SNew(SNavigationPathfindingAction).Text(SelectLabel)
			.OnClicked_Lambda([this, Target]()
			{
				InspectPathfindingRole(Target);
				return FReply::Handled();
			})
		];
	if (FocusBounds.IsSet())
	{
		const FBox Bounds = FocusBounds.GetValue();
		Content->AddSlot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SNavigationPathfindingAction).Text(LOCTEXT("ItemFocus", "Focus"))
			.ToolTipText(LOCTEXT("ItemFocusTip", "Frame the recorded item. Disabled when no geometry is available."))
			.IsEnabled_Lambda([Bounds]() { return Bounds.IsValid && FNavigationObjectResolver::CanFocusCamera(); })
			.OnClicked_Lambda([this, Target, Bounds]()
			{
				const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
				if (const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(Target.Query); Query && Bounds.IsValid)
				{
					FNavigationObjectResolver::Focus(Query->RecordingTime, Bounds, View.ResolveWorld(*Query));
				}
				return FReply::Handled();
			})
		];
	}
	return UE::Navigation::Rewind::MakeHoverPreviewRow(Model.ToSharedRef(), Target, Content);
}

void SNavigationViewportOverlay::FillPathfindTab(double CursorTime)
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	SVerticalBox* Panel = TabPanels[static_cast<int32>(ECardTab::Pathfind)].Get();
	Panel->ClearChildren();
	PathfindingContextHeader->ClearChildren();
	if (!View.bQueryDetails || bPathfindingGeometryCard)
	{
		FillPathfindingContext(CursorTime);
		return;
	}
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	const auto AddText = [&Panel](const FText& Text)
	{
		Panel->AddSlot().AutoHeight().Padding(0.f, 2.f)[SNew(STextBlock).Text(Text).AutoWrapText(true)];
	};
	if (!Query)
	{
		AddText(LOCTEXT("QueryNotRetained", "Pathfind no longer retained. Deselect it or choose another recorded pathfind."));
		NavmeshChip = LOCTEXT("RecordNotRetained", "Not retained");
		return;
	}
	const bool bRecordedLater = !FNavigationPathfindingViewModel::IsRecordingVisible(Query->RecordingTime, CursorTime);
	if (bRecordedLater || (Model->SelectedWorldId && View.ResolveWorld(*Query) != Model->SelectedWorldId))
	{
		const bool bLater = bRecordedLater;
		NavmeshChip = bLater ? LOCTEXT("RecordAfterCursor", "Recorded after cursor") : LOCTEXT("RecordOtherWorld", "Recorded in another world");
		AddText(bLater ? FText::Format(LOCTEXT("LaterRecord", "Recorded at {0} s; cursor is {1} s."),
			FText::AsNumber(Query->RecordingTime), FText::AsNumber(CursorTime)) :
			LOCTEXT("OtherWorldRecord", "Select the pathfind's recorded world to show its geometry."));
		if (bLater)
		{
			Panel->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0.f, 2.f)
			[
				SNew(SNavigationPathfindingAction).Text(LOCTEXT("ShowRecord", "Show record"))
				.ToolTipText(LOCTEXT("ShowRecordTip", "Move the cursor to the time this pathfind was recorded."))
				.OnClicked_Lambda([this]()
				{
					FNavigationPathfindingViewModel& Current = Model->GetPathfindingViewModel();
					Current.SelectQuery(Current.SelectedQuery);
					return FReply::Handled();
				})
			];
		}
	}
	if (Query && !bRecordedLater && (!Model->SelectedWorldId || View.ResolveWorld(*Query) == Model->SelectedWorldId)
		&& (View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Polygon || View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Link))
	{
		NavmeshChip = LOCTEXT("HistoricalGeometryUnavailable", "Historical geometry unavailable");
		AddText(HistoricalGeometryReason.IsEmpty() ?
			LOCTEXT("HistoricalGeometryReason", "Its shape is unavailable at this pathfind's recording time; recorded ids and costs remain available.") :
			FText::Format(LOCTEXT("HistoricalGeometryReasonDetail", "{0} Recorded ids and costs remain available."), HistoricalGeometryReason));
	}


	if (!View.bQueryDetails)
	{
		return;
	}

	TArray<FNavigationPathfindingIssue> Issues;
	View.ReadQueryIssues(Query->Id, CursorTime, Issues);
	for (const FNavigationPathfindingIssue& Issue : Issues)
	{
		TabPanels[static_cast<int32>(ECardTab::Issues)]->AddSlot().AutoHeight()
		[UE::Navigation::Rewind::MakePathfindingIssueCard(Model.ToSharedRef(), Issue)];
		++IssueCount;
	}

	TabLabels[static_cast<int32>(ECardTab::Issues)] =
		FText::Format(View.SelectedItem.Kind == ENavigationPathfindingTargetKind::Query ?
			LOCTEXT("IssuesTab", "Issues ({0})") : LOCTEXT("PathfindIssuesTab", "Pathfind issues ({0})"), IssueCount);

	const FNavigationPathfindingTarget Target = View.SelectedItem;

	const FNavigationPathfindingItemDetails Details = View.ReadItemDetails(Target);
	using ESection = ENavigationPathfindingDetailSection;
	TSharedRef<SVerticalBox> EngineRequest = SNew(SVerticalBox);
	TSharedRef<SVerticalBox> EnginePath = SNew(SVerticalBox);
	TSharedRef<SVerticalBox> EngineItem = EngineRequest;
	TSharedRef<SVerticalBox> Projections = SNew(SVerticalBox);
	for (const FNavigationPathfindingDetailRow& Row : Details.Rows)
	{
		Panel = Row.Section == ESection::EngineRequest ? &EngineRequest.Get() :
			Row.Section == ESection::EnginePath ? &EnginePath.Get() :
			Row.Section == ESection::EngineItem ? &EngineItem.Get() :
			Row.Section == ESection::Projections ? &Projections.Get() :
			TabPanels[static_cast<int32>(Row.Section == ESection::Endpoints ? ECardTab::Endpoints :
				Row.Section == ESection::Path ? ECardTab::Path : ECardTab::Pathfind)].Get();
		const bool bShowActions = Row.bSelect && Row.Target != Target;
		TSharedPtr<SWidget> Actions;
		if (bShowActions)
		{
			Actions = UE::Navigation::Rewind::MakePathfindingItemActions(Model.ToSharedRef(), Row.Target, Row.Bounds);
		}
		const TAttribute<float> ValueWrapWidth = TAttribute<float>::CreateLambda([this, bShowActions]()
		{
			return FMath::Max(60.f, UE::Navigation::Rewind::GetCardWidth(ViewportWidth) -
				(bShowActions ? 320.f : 180.f));
		});
		TSharedRef<SWidget> DetailRow = UE::Navigation::Rewind::MakePathfindingDetailRow(
			Row.Label, Row.Value, Row.ToolTip, ValueWrapWidth, Actions);
		Panel->AddSlot().AutoHeight().Padding(2.f, 3.f)
		[bShowActions ? UE::Navigation::Rewind::MakeHoverPreviewRow(Model.ToSharedRef(), Row.Target, DetailRow) : DetailRow];
	}
	const auto AddDisclosure = [](SVerticalBox& Parent, const FText& Heading, TSharedRef<SVerticalBox> Content)
	{
		if (Content->NumSlots())
		{
			Parent.AddSlot().AutoHeight().Padding(0.f, 4.f)[SNew(SNavigationDisclosure).Heading(Heading)[Content]];
		}
	};
	AddDisclosure(*TabPanels[static_cast<int32>(ECardTab::Path)], LOCTEXT("EngineDetails", "Engine details"), EnginePath);
	if (EnginePath->NumSlots())
	{
		EngineDetailsPanels[static_cast<int32>(ECardTab::Path)] = EnginePath;
	}

	AddDisclosure(*TabPanels[static_cast<int32>(ECardTab::Endpoints)], LOCTEXT("EngineDetails", "Engine details"), Projections);

	if (Target.Kind == ENavigationPathfindingTargetKind::Query && Query->Diagnostics.HasCorridor())
	{
		TMap<uint64, FBox> PolygonBounds;
		const TSharedRef<FNavigationPathfindingDrawData> DrawData = FNavigationPathfindingDrawData::Build(*Model, Target.Query, 0.);
		for (const FNavigationPathfindingDrawLine& Line : DrawData->Lines)
		{
			if (Line.Target.Kind == ENavigationPathfindingTargetKind::Polygon)
			{
				FBox& Bounds = PolygonBounds.FindOrAdd(Line.Target.ItemId, FBox(ForceInit));
				Bounds += Line.Start;
				Bounds += Line.End;
			}
		}
		for (const FNavigationPathfindingDrawTriangle& Triangle : DrawData->Triangles)
		{
			if (Triangle.Target.Kind == ENavigationPathfindingTargetKind::Polygon)
			{
				FBox& Bounds = PolygonBounds.FindOrAdd(Triangle.Target.ItemId, FBox(ForceInit));
				Bounds += Triangle.A;
				Bounds += Triangle.B;
				Bounds += Triangle.C;
			}
		}

		UE::Navigation::FUnpackedPathfindingCorridor UnpackedCorridor;
		if (Query->Diagnostics.IsCorridorPacked())
		{
			UE::Navigation::UnpackPathfindingCorridor(Query->Diagnostics, UnpackedCorridor);
		}
		const TArray<uint64>& Corridor = Query->Diagnostics.IsCorridorPacked() ? UnpackedCorridor.Corridor : Query->Diagnostics.Corridor;
		const TSharedRef<SVerticalBox> Polygons = SNew(SVerticalBox);
		for (const uint64 Ref : Corridor)
		{
			const FNavigationPathfindingTarget Polygon{Target.Query, ENavigationPathfindingTargetKind::Polygon, Ref};
			const FBox* Bounds = PolygonBounds.Find(Ref);
			Polygons->AddSlot().AutoHeight().Padding(0.f, 3.f)
			[
				MakePolygonRow(Polygon, FText::Format(LOCTEXT("CorridorPolygonRef", "Polygon {0}"), View.GetIdText(Ref)),
					FText::GetEmpty(), LOCTEXT("SelectCorridorPolygon", "Select"), Bounds ? *Bounds : FBox(ForceInit))
			];
		}
		AddDisclosure(*TabPanels[static_cast<int32>(ECardTab::Path)],
			FText::Format(LOCTEXT("CorridorPolygons", "Corridor polygons ({0})"), Corridor.Num()), Polygons);
	}

	if (!Details.Polygons.IsEmpty())
	{
		Panel = TabPanels[static_cast<int32>(ECardTab::Pathfind)].Get();
		TSharedRef<SVerticalBox> Polygons = SNew(SVerticalBox);
		TMap<FString, int32> AreaCounts;
		for (const FNavigationPathfindingPolygonRow& Row : Details.Polygons)
		{
			++AreaCounts.FindOrAdd(Row.Area.ToString());

			if (Row.Area.ToString() != TEXT("Default"))
			{
				EngineItem->AddSlot().AutoHeight()
				[SNew(STextBlock).Text(FText::Format(LOCTEXT("PolygonCosts", "{0}: Travel cost {1}, Entering cost {2}"),
					Row.Area, Row.TravelCost, Row.EnteringCost)).AutoWrapText(true)];
			}

			Polygons->AddSlot().AutoHeight().Padding(0.f, 3.f)
			[MakePolygonRow(Row.Target, Row.GetDescription(), Row.AreaToolTip, LOCTEXT("InspectPolygon", "Inspect"))];
		}

		if (Target.Kind == ENavigationPathfindingTargetKind::Segment)
		{
			TArray<FString> Areas;
			AreaCounts.KeySort([](const FString& Left, const FString& Right)
			{
				return Left < Right;
			});
			for (const TPair<FString, int32>& Area : AreaCounts)
			{
				Areas.Add(FString::Printf(TEXT("%s x%d"), *Area.Key, Area.Value));
			}

			Panel->AddSlot().AutoHeight()
			[SNew(STextBlock).Text(FText::Format(LOCTEXT("CrossesAreas", "Crosses {0}"),
				FText::FromString(FString::Join(Areas, TEXT(", "))))).AutoWrapText(true)];
			AddDisclosure(*Panel, FText::Format(LOCTEXT("CrossedPolygons", "Crossed polygons ({0})"), Details.Polygons.Num()), Polygons);
		}
		else
		{
			Panel->AddSlot().AutoHeight()[Polygons];
		}
	}

	AddDisclosure(*TabPanels[static_cast<int32>(ECardTab::Pathfind)], LOCTEXT("EngineDetails", "Engine details"), EngineRequest);
	if (Target.Kind != ENavigationPathfindingTargetKind::Query)
	{
		return;
	}

	// Like the row it replaces, the coverage shows only when corridor polygons are missing, to explain partial drawing.
	Panel = TabPanels[static_cast<int32>(ECardTab::Path)].Get();
	FNavigationPathfindingItemContext CoverageContext;
	Model->BuildPathfindingItemContext(Query->Id, CoverageContext);
	const FNavigationEventReadModel::FPathTileCoverage Coverage = Model->GetPathTileCoverage(Query->Id, CoverageContext);
	const FText CoverageText = UE::Navigation::Rewind::GetPathTileCoverageText(Coverage.CorridorPolygons,
		Coverage.CoveredPolygons, Coverage.DroppedPolygons, Coverage.MaxWaitSeconds);
	if (!CoverageText.IsEmpty())
	{
		Panel->AddSlot().AutoHeight()
		[SNew(STextBlock).Text(CoverageText).AutoWrapText(true).ToolTipText(LOCTEXT("SnapshotCoverage", "Polygon snapshots cover squares around players and the editor camera. Missing shapes do not prove missing navigability."))];
	}

	if (Query->AsyncId)
	{
		Panel = TabPanels[static_cast<int32>(ECardTab::Path)].Get();
		const FNavigationPathfindingAsyncTiming Timing = View.ReadAsyncTiming(View.SelectedQuery, CursorTime);
		const FText Wait = Timing.Queued.IsSet() && Timing.Solve.IsSet() ?
			UE::Navigation::Rewind::GetPathfindingDurationText(Timing.Solve.GetValue() - Timing.Queued.GetValue()) :
			LOCTEXT("TimingAbsent", "Not recorded through the cursor");
		AddText(FText::Format(LOCTEXT("QueueWait", "Queue wait: {0}"), Wait));
		const FText Delivery = Timing.Delivery.IsSet() ?
			UE::Navigation::Rewind::GetPathfindingDurationText(FMath::Max(0., Timing.Delivery.GetValue() - Query->RecordingTime)) :
			LOCTEXT("TimingAbsent", "Not recorded through the cursor");
		GetEngineDetailsPanel(ECardTab::Path).AddSlot().AutoHeight()
		[SNew(STextBlock).Text(FText::Format(LOCTEXT("DeliveryDelay", "Delivery delay: {0}"), Delivery)).AutoWrapText(true)];
	}

	TArray<FNavigationPathfindingRepathRow> RepathRows;
	View.ReadRepathRows(View.SelectedQuery, CursorTime, RepathRows);
	if (!RepathRows.IsEmpty())
	{
		Panel = TabPanels[static_cast<int32>(ECardTab::Repath)].Get();
		const bool bInferred = RepathRows.ContainsByPredicate([](const FNavigationPathfindingRepathRow& Row)
		{
			return Row.Kind == ENavigationPathfindingRepathRowKind::InferredPreviousQuery;
		});
		AddText(bInferred ? LOCTEXT("InferredRequeryTrail", "Inferred repath link") : LOCTEXT("RepathTrail", "Recorded cause trail"));
		for (const FNavigationPathfindingRepathRow& Row : RepathRows)
		{
			const FText Fact = FText::Format(LOCTEXT("RepathFact", "{0} s - {1}"), FText::AsNumber(Row.Time), Row.Text);
			TSharedPtr<SWidget> Actions;
			if (Row.DirtyEventIndex != MAX_uint64 || Row.Query != View.SelectedQuery)
			{
				Actions = SNew(SNavigationPathfindingAction).Text(LOCTEXT("InspectRepath", "Inspect"))
				.OnClicked_Lambda([this, Row]()
				{
					FNavigationPathfindingViewModel& Current = Model->GetPathfindingViewModel();
					if (Row.DirtyEventIndex != MAX_uint64)
					{
						Current.OpenRelatedDirty(Row.Query.SessionGeneration, Row.DirtyEventIndex);
					}
					else
					{
						Current.SelectQuery(Row.Query);
					}

					return FReply::Handled();
				});
			}

			(Row.Kind == ENavigationPathfindingRepathRowKind::PreviousQuery ? GetEngineDetailsPanel(ECardTab::Repath) : *Panel).AddSlot().AutoHeight().Padding(2.f, 3.f)
			[UE::Navigation::Rewind::MakePathfindingDetailRow(LOCTEXT("RepathEvent", "Repath cause"),
				Fact, FText::GetEmpty(), 160.f, Actions)];
		}
	}

	TArray<FNavigationPathfindingDirtyRelationship> Relationships;
	View.ReadQueryDirty(View.SelectedQuery, CursorTime, Relationships);
	if (!Relationships.IsEmpty())
	{
		TabPanels[static_cast<int32>(ECardTab::Dirty)]->AddSlot().AutoHeight()
		[UE::Navigation::Rewind::MakeQueryDirtyList(Model.ToSharedRef(), View.SelectedQuery, CursorTime)];
		TabLabels[static_cast<int32>(ECardTab::Dirty)] = FText::Format(LOCTEXT("NavmeshChangesTab", "Navmesh changes ({0})"), Relationships.Num());
	}

}

bool SNavigationViewportOverlay::IsCurrentSession() const
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	return Debugger && Model->IsSessionCurrent(Debugger->GetAnalysisSessionAsShared(), Model->GetSessionGeneration());
}

void SNavigationViewportOverlay::FillPathfindingContext(double CursorTime)
{
	using EKind = ENavigationPathfindingTargetKind;
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	FNavigationCursorState Shown;
	Model->StateModel.ReadAt(bPathfindingGeometryCard ? CardTime : CursorTime, 1., Shown);
	const FNavigationCursorMesh* const Mesh = Shown.Meshes.Find(LastHit.NavDataId);
	const FNavigationCursorTile* const Tile = Mesh ? Mesh->Tiles.Find(LastHit.Tile) : nullptr;
	const FNavigationTilePolygons* const Polygons = Tile && Tile->HasCurrentPolygons() ? Tile->Polygons.Get() : nullptr;
	if (!Mesh || !Tile || !Polygons || Mesh->bRemoved)
	{
		return;
	}

	const bool bLink = Polygons->Links.IsValidIndex(LastHit.LinkIndex);
	if (!bLink && !Polygons->Areas.IsValidIndex(LastHit.PolygonIndex))
	{
		return;
	}

	const uint64 ItemId = bLink ? Polygons->Links[LastHit.LinkIndex].Id : Polygons->PolyRefBase + LastHit.PolygonIndex;
	FNavigationPathfindingScope Scope;
	const FNavigationRecordedMesh* const RecordedMesh = Model->Meshes.FindByPredicate([this](const FNavigationRecordedMesh& Candidate)
	{
		return Candidate.ObjectId == RewindDebugger::FObjectId(LastHit.NavDataId);
	});
	if (!RecordedMesh)
	{
		return;
	}

	Scope.WorldId = RecordedMesh->WorldId;
	Scope.NavmeshObjectId = LastHit.NavDataId;
	Scope.End = CursorTime;
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (Debugger)
	{
		const TRange<double> Range = Debugger->GetCurrentViewRange();
		Scope.Begin = Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX;
		Scope.End = FMath::Min(Scope.End, Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX);
	}

	TArray<FNavigationPathfindingViewModel::FQueryPtr> Queries;
	View.ReadQueries(Scope, Queries);
	if (bPathfindingGeometryCard)
	{
		Queries.Reset();
		const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
		if (Query)
		{
			Queries.Add(Query);
		}
	}

	TArray<FNavigationPathfindingViewModel::FQueryPtr> Related;
	constexpr int32 MaximumContextQueries = 64;
	bool bContextLimitReached = false;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(ECardTab::Pathfind)];
	for (const FNavigationPathfindingViewModel::FQueryPtr& Query : Queries)
	{
		if (View.ResolveWorld(*Query) != RecordedMesh->WorldId || View.ResolveNavmesh(*Query) != LastHit.NavDataId)
		{
			continue;
		}

		bool bMember = !bLink && UE::Navigation::FindPathfindingCorridorIndex(Query->Diagnostics, ItemId) != INDEX_NONE;
		if (bLink)
		{
			TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
			const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query->IsPointsPacked()
				? (UE::Navigation::UnpackPathfindingPoints(*Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
				: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query->Points);
			for (int32 PointIndex = 0; PointIndex + 1 < QueryPoints.Num(); ++PointIndex)
			{
				bMember |= FNavigationPathfindingDrawData::IsLinkTraversal(Polygons->Links[LastHit.LinkIndex], QueryPoints[PointIndex].Link,
					QueryPoints[PointIndex].Location, QueryPoints[PointIndex + 1].Location);
			}
		}
		if (!bMember)
		{
			continue;
		}
		if (Related.Num() >= MaximumContextQueries)
		{
			bContextLimitReached = true;
			break;
		}

		FNavigationCursorState Historical;
		Model->StateModel.ReadAt(Query->RecordingTime, 1., Historical);
		const FNavigationCursorMesh* const HistoricalMesh = Historical.Meshes.Find(LastHit.NavDataId);
		const FNavigationCursorTile* const HistoricalTile = HistoricalMesh ? HistoricalMesh->Tiles.Find(LastHit.Tile) : nullptr;
		if (!HistoricalMesh || !HistoricalMesh->IsTileGeometryVisible(LastHit.Tile)
			|| !HistoricalTile || !HistoricalTile->HasCurrentPolygons() ||
			(HistoricalTile->Polygons.Get() != Polygons &&
				(!Polygons->ContentHash || HistoricalTile->Polygons->ContentHash != Polygons->ContentHash)) ||
			HistoricalTile->LastRebuilt != Tile->LastRebuilt)
		{
			continue;
		}

		Related.Add(Query);
		const FNavigationPathfindingQueryKey Key = View.MakeKey(Query->Id);
		int32 LinkIndex = INDEX_NONE;
		if (bLink)
		{
			const TSharedRef<FNavigationPathfindingDrawData> Data = FNavigationPathfindingDrawData::Build(*Model, Key, 0.);
			LinkIndex = Data->Links.IndexOfByKey(Polygons->Links[LastHit.LinkIndex]);
		}
		const FNavigationPathfindingItemDetails Details = View.ReadItemDetails({Key, bLink ? EKind::Link : EKind::Polygon, ItemId, LinkIndex});
		Panel.AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0.f, 4.f)
		[
			SNew(SNavigationPathfindingAction).Text(FText::Format(LOCTEXT("ContextIdentity", "Pathfind #{0}"), View.GetIdText(Query->Id)))
			.ToolTipText(View.GetIdentityToolTip(*Query))
			.OnClicked_Lambda([this, Key]()
			{
				Model->GetPathfindingViewModel().SelectQuery(Key);
				ShowQueryDetails();
				return FReply::Handled();
			})
		];
		for (const FNavigationPathfindingPolygonRow& Row : Details.Polygons)
		{
			SVerticalBox& Engine = GetEngineDetailsPanel(ECardTab::Pathfind);
			Engine.AddSlot().AutoHeight().Padding(2.f, 3.f)
			[UE::Navigation::Rewind::MakePathfindingDetailRow(LOCTEXT("ContextCorridor", "Corridor position"),
				Row.CorridorIndex, FText::GetEmpty(), 160.f)];
			if (Row.Area.ToString() == TEXT("Default"))
			{
				continue;
			}

			Engine.AddSlot().AutoHeight().Padding(2.f, 3.f)
			[UE::Navigation::Rewind::MakePathfindingDetailRow(LOCTEXT("ContextTravelCost", "Travel cost"),
				Row.TravelCost, FText::GetEmpty(), 160.f)];
			Engine.AddSlot().AutoHeight().Padding(2.f, 3.f)
			[UE::Navigation::Rewind::MakePathfindingDetailRow(LOCTEXT("ContextEnteringCost", "Entering cost"),
				Row.EnteringCost, FText::GetEmpty(), 160.f)];
		}
		if (bLink)
		{
			for (const FNavigationPathfindingDetailRow& Row : Details.Rows)
			{
				TSharedPtr<SWidget> Actions;
				if (Row.bSelect)
				{
					Actions = UE::Navigation::Rewind::MakePathfindingItemActions(Model.ToSharedRef(), Row.Target, Row.Bounds);
				}
				TSharedRef<SWidget> DetailRow = UE::Navigation::Rewind::MakePathfindingDetailRow(
					Row.Label, Row.Value, Row.ToolTip, Row.bSelect ? 100.f : 160.f, Actions);
				Panel.AddSlot().AutoHeight().Padding(2.f, 3.f)
				[Row.bSelect ? UE::Navigation::Rewind::MakeHoverPreviewRow(Model.ToSharedRef(), Row.Target, DetailRow) : DetailRow];
			}
		}
	}

	if (bContextLimitReached)
	{
		Panel.AddSlot().AutoHeight().Padding(2.f, 3.f)
		[SNew(STextBlock).AutoWrapText(true).Text(LOCTEXT("PathfindingContextLimit",
			"Additional pathfinds are omitted. Narrow the visible time range to inspect them."))];
	}


}

bool SNavigationViewportOverlay::IsHoverCurrent() const
{
	return IsCurrentSession() && HoverGeneration == Model->GetSessionGeneration()
		&& (bItemSelected ? HoverWorldId == Model->SelectedWorldId
			: HoverWorldRevision == Model->WorldSelectionRevision && HoverEligibleRevision == Model->EligibleMeshesRevision)
		&& HoverSelection == Model->SelectedObjectId;
}

bool SNavigationViewportOverlay::IsCardShown() const
{
	if (!GetDefault<UNavigationRewindSettings>()->bShowNavigation)
	{
		return false;
	}

	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	return (View.bQueryDetails && View.SelectedQuery.QueryId && IsCurrentSession()) || (bHasHit && IsHoverCurrent());
}

float SNavigationViewportOverlay::GetInspectorTop() const
{
	return 44.f;
}

bool SNavigationViewportOverlay::HoldsCardCapture() const
{
	const TSharedPtr<const FSlateUser> CursorUser = FSlateApplication::Get().GetCursorUser();
	for (TSharedPtr<SWidget> Widget = CursorUser ? CursorUser->GetCursorCaptor() : nullptr; Widget; Widget = Widget->GetParentWidget())
	{
		if (Widget == Inspector)
		{
			return true;
		}
	}
	return false;
}

bool SNavigationViewportOverlay::IsCardUnderCursor() const
{
	// The hovered flag changes only with mouse events routed to the card; the cursor against the card's last arranged
	// geometry does not depend on them.
	return IsCardShown() && (HoldsCardCapture()
		|| Inspector->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos()));
}

int64 SNavigationViewportOverlay::ComputeLiveCardEpoch(bool bLive, double NowSeconds, double RefreshSeconds)
{
	return bLive && RefreshSeconds > 0. ? 1 + static_cast<int64>(NowSeconds / RefreshSeconds) : 0;
}

int64 SNavigationViewportOverlay::GetLiveCardEpoch(double CursorTime, bool& bOutFollowingTail) const
{
	bOutFollowingTail = false;
	const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
	const bool bLive = Session && !Session->IsAnalysisComplete();
	bOutFollowingTail = Debugger && bLive && CursorTime >= Debugger->GetRecordingDuration() - 0.1;
	return ComputeLiveCardEpoch(bLive, FPlatformTime::Seconds(), UE::Navigation::Rewind::GLiveCardRefreshSeconds);
}

void SNavigationViewportOverlay::QuantizeCardKey(FCardKey& Key, int64 LiveEpoch, bool bFollowingTail)
{
	if (LiveEpoch == 0)
	{
		return;
	}

	// While recording is live, the revisions and the scrolling timeline range change every frame; the card catches up
	// at a fixed rate instead.
	Key.Revision = 0;
	Key.ViewRange = TRange<double>::All();
	Key.LiveEpoch = LiveEpoch;
	if (bFollowingTail)
	{
		Key.Time = 0.;
	}
}

void SNavigationViewportOverlay::UpdateCard(const FNavigationHoverHit& Hit, const FNavigationCursorState& State)
{
	if (Model->GetPathfindingViewModel().bQueryDetails)
	{
		return;
	}
	const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const TRange<double> ViewRange = Debugger ? Debugger->GetCurrentViewRange() : TRange<double>::All();
	FCardKey Key{Hit.NavDataId, Hit.Tile, Hit.PolygonIndex, Hit.LinkIndex, State.Time, Model->Revision,
		Model->GetPathfindingViewModel().SelectionRevision, ViewRange};
	bool bFollowingTail = false;
	const int64 LiveEpoch = GetLiveCardEpoch(State.Time, bFollowingTail);
	QuantizeCardKey(Key, LiveEpoch, bFollowingTail);
	if (Key != CardKey)
	{
		CardKey = Key;
		UpdateInspector(Hit, State);
	}
}

FText SNavigationViewportOverlay::GetWorldLabel() const
{
	if (!IsCurrentSession())
	{
		return FText::FromString(FNavigationWorldSelectionResult().Label);
	}

	const FNavigationWorldSelectionResult& Selection = Model->GetWorldSelection();
	const FNavigationWorldCandidate* const World = Algo::FindBy(
		Model->GetWorldCandidates(), Selection.WorldId, &FNavigationWorldCandidate::WorldId);
	if (!World)
	{
		return FText::FromString(Selection.Label);
	}

	const FText Name = World->Name.IsEmpty() ? LOCTEXT("UnnamedWorld", "Unnamed world") : FText::FromString(World->Name);
	if (World->Role == ENavigationRecordedWorldRole::DedicatedServer
		|| World->Role == ENavigationRecordedWorldRole::ListenServer)
	{
		return FText::Format(LOCTEXT("ServerNavmesh", "Server navmesh - {0}"), Name);
	}

	if (World->Role == ENavigationRecordedWorldRole::Client)
	{
		return FText::Format(LOCTEXT("ClientNavmesh", "Client navmesh - {0}"), Name);
	}

	return FText::Format(LOCTEXT("LocalNavmesh", "Local navmesh - {0}"), Name);
}

FText SNavigationViewportOverlay::GetWorldHint() const
{
	if (!IsCurrentSession())
	{
		return FText::GetEmpty();
	}

	const FNavigationWorldSelectionResult& Selection = Model->GetWorldSelection();
	FString Hint = Selection.Label + TEXT(" ") + Selection.Hint;
	const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const FNavigationCursorState& State = WorldHintStateCache.ReadAt(Model->StateModel,
		Model->GetSessionGeneration(), Debugger ? Debugger->GetScrubTime() : 0., 1.);
	const FName Names[] = {"ai.debug.nav.Tiles.WindowTiles", "ai.debug.nav.Tiles.BytesPerSecond"};
	TOptional<double> Values[2];
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
	{
		double LatestTime = -DBL_MAX;
		for (const TPair<uint64, FNavigationCursorMesh>& Mesh : State.Meshes)
		{
			if (Mesh.Key != 0 && !Model->IsMeshEligible(Mesh.Key))
			{
				continue;
			}
			if (Mesh.Key != 0 && Model->SelectedObjectId.GetMainId() != 0 && Mesh.Key != Model->SelectedObjectId.GetMainId())
			{
				continue;
			}
			const double* const Time = Mesh.Value.SettingTimes.Find(Names[Index]);
			const double* const Recorded = Mesh.Value.Settings.Find(Names[Index]);
			if (Recorded && Time && *Time >= LatestTime)
			{
				Values[Index] = *Recorded;
				LatestTime = *Time;
			}
		}
	}
	if (Values[0].IsSet() && Values[1].IsSet())
	{
		Hint += TEXT("\n") + FText::Format(LOCTEXT("RecordedPolygonLimits", "Recorded with polygon area {0} tiles, bandwidth {1} KB/s"),
			FText::AsNumber(Values[0].GetValue()), FText::AsNumber(Values[1].GetValue() / 1024.)).ToString();
	}
	return FText::FromString(Hint);
}

FNavigationHoverHit SNavigationViewportOverlay::HitTest(const FNavigationCursorState& State,
	const TArray<uint64>& NavDataIds, const FVector& Origin, const FVector& Direction,
	double ZOffset, int32 Overlays, double Hold, const FNavigationHoverPixelScale& PixelScale, FNavigationHoverPick* OutPick,
	const FNavigationPathfindingPickView* PickView, const FNavigationDrawRange& DrawRange)
{
	constexpr double LinkTolerancePixels = 7.;
	constexpr double LinkDepthTolerance = 20.;
	FNavigationHoverHit Hit;
	// The surface depth is final only after every tile, so link candidates wait for it.
	TArray<TPair<double, FNavigationHoverHit>> LinkHits;
	TArray<TPair<FDebugRenderSceneProxy::FDebugLine, FNavigationHoverHit>> LinkSegments;
	FNavMeshSceneProxyData LinkData;
	for (const TPair<uint64, FNavigationCursorMesh>& Mesh : State.Meshes)
	{
		if (Mesh.Value.bRemoved || !NavDataIds.Contains(Mesh.Key))
		{
			continue;
		}
		const FVector Offset = UNavigationRewindRenderingComponent::GetDrawOffset(Mesh.Value, ZOffset);
		for (const TPair<FNavigationTileKey, FNavigationCursorTile>& Tile : Mesh.Value.Tiles)
		{
			// The same test the drawing uses, so only drawn tiles, polygons and links can be picked.
			if (!DrawRange.ContainsTile(Mesh.Value, Tile.Key, Tile.Value, Offset))
			{
				continue;
			}

			const TSharedPtr<const FNavigationTilePolygons> Polygons = Tile.Value.HasCurrentPolygons() && Mesh.Value.IsTileGeometryVisible(Tile.Key) ?
				Tile.Value.Polygons : nullptr;
			const double RebuiltAge = State.Time - Tile.Value.LastRebuilt;
			const bool bStateVisible = (Tile.Value.State == ENavigationTileState::Queued && (Overlays & 2) != 0)
				|| (Tile.Value.State == ENavigationTileState::Running && (Overlays & 4) != 0)
				|| (RebuiltAge >= 0. && RebuiltAge < Hold && (Overlays & 8) != 0);
			if (Polygons && ((Overlays & 16) != 0 || bStateVisible))
			{
				const bool bIntersectsTile = !Tile.Value.Bounds.IsValid || UE::Navigation::Rewind::IntersectBox(Origin, Direction,
					Tile.Value.Bounds.ShiftBy(Offset)) != DBL_MAX;
				for (int32 Index = 0; bIntersectsTile && Index + 2 < Polygons->TriangleIndices.Num(); Index += 3)
				{
					double Distance = 0.;
					if (UE::Navigation::Rewind::IntersectTriangle(Origin, Direction,
						Polygons->Vertices[Polygons->TriangleIndices[Index]] + Offset,
						Polygons->Vertices[Polygons->TriangleIndices[Index + 1]] + Offset,
						Polygons->Vertices[Polygons->TriangleIndices[Index + 2]] + Offset, Distance) && Distance < Hit.Distance)
					{
						const FVector4 Clip = PickView ? PickView->ViewProjection.TransformFVector4(
							FVector4(Origin + Direction * Distance, 1.)) : FVector4(0., 0., 0., 1.);
						if (Clip.W > 0. && Clip.Z <= Clip.W)
						{
							Hit = {Mesh.Key, Tile.Key, Polygons->TrianglePolygons[Index / 3], INDEX_NONE, Distance};
						}
					}
				}
				for (int32 Index = 0; Index < Polygons->Links.Num(); ++Index)
				{
					if ((Overlays & 16) == 0)
					{
						break;
					}
					// The renderer draws every link of a tile in range, so the tile test above is the only range test here.
					// Test the arc segments the renderer draws, not the straight start-to-end segment.
					LinkData.NavLinkLines.Reset();
					LinkData.NavMeshDrawOffset = Offset;
					UNavigationRewindRenderingComponent::GatherLinkLines(Mesh.Value, Polygons->Links[Index], LinkData);
					for (const FDebugRenderSceneProxy::FDebugLine& Line : LinkData.NavLinkLines)
					{
						LinkSegments.Emplace(Line, FNavigationHoverHit{Mesh.Key, Tile.Key, INDEX_NONE, Index, 0.});
					}
				}
			}
			else if (!Polygons && Tile.Value.Bounds.IsValid)
			{
				const double Distance = UE::Navigation::Rewind::IntersectBox(Origin, Direction, Tile.Value.Bounds.ShiftBy(Offset));
				if (bStateVisible && Distance < Hit.Distance)
				{
					Hit = {Mesh.Key, Tile.Key, INDEX_NONE, INDEX_NONE, Distance};
				}
			}
		}
	}
	FNavigationPathfindingDrawData ProjectedLinkData;
	if (PickView)
	{
		ProjectedLinkData.Lines.SetNum(1);
	}
	for (const TPair<FDebugRenderSceneProxy::FDebugLine, FNavigationHoverHit>& Segment : LinkSegments)
	{
		const FDebugRenderSceneProxy::FDebugLine& Line = Segment.Key;
		if (PickView)
		{
			FNavigationPathfindingDrawLine& ProjectedLine = ProjectedLinkData.Lines[0];
			ProjectedLine.Start = Line.Start;
			ProjectedLine.End = Line.End;
			ProjectedLine.Target.Kind = ENavigationPathfindingTargetKind::Link;
			const FNavigationPathfindingHit Pick = ProjectedLinkData.Pick(Origin, Direction,
				PixelScale.Constant, PixelScale.PerDistance, Hit.Distance, PickView);
			if (Pick.bHit)
			{
				FNavigationHoverHit Candidate = Segment.Value;
				Candidate.Distance = Pick.Distance;
				LinkHits.Emplace(Pick.Pixels, Candidate);
			}
			continue;
		}
		const FVector Start = Line.Start - Origin;
		const FVector Delta = Line.End - Line.Start;
		const double StartDepth = FVector::DotProduct(Start, Direction);
		const double DepthDelta = FVector::DotProduct(Delta, Direction);
		const FVector PerpendicularStart = Start - Direction * StartDepth;
		const FVector PerpendicularDelta = Delta - Direction * DepthDelta;
		const double A = PerpendicularStart.SquaredLength();
		const double B = FVector::DotProduct(PerpendicularStart, PerpendicularDelta);
		const double C = PerpendicularDelta.SquaredLength();
		const double ScaleStart = PixelScale.GetPixelSize(StartDepth);
		const double ScaleDelta = PixelScale.PerDistance * DepthDelta;
		const double Denominator = C * ScaleStart - B * ScaleDelta;
		double MinAlpha = 0.;
		double MaxAlpha = 1.;
		if (!FMath::IsNearlyZero(DepthDelta))
		{
			const double NearAlpha = (1.e-3 - StartDepth) / DepthDelta;
			const double FarAlpha = (FMath::Min(10000000., Hit.Distance + LinkDepthTolerance) - StartDepth) / DepthDelta;
			MinAlpha = FMath::Max(MinAlpha, FMath::Min(NearAlpha, FarAlpha));
			MaxAlpha = FMath::Min(MaxAlpha, FMath::Max(NearAlpha, FarAlpha));
		}
		if (MinAlpha > MaxAlpha || (FMath::IsNearlyZero(DepthDelta) && (StartDepth <= 0. || StartDepth > FMath::Min(10000000., Hit.Distance + LinkDepthTolerance))))
		{
			continue;
		}
		const double StationaryAlpha = !FMath::IsNearlyZero(Denominator) ?
			(A * ScaleDelta - B * ScaleStart) / Denominator : MinAlpha;
		double Pixels = DBL_MAX;
		double Distance = 0.;
		for (double Alpha : {MinAlpha, MaxAlpha, FMath::Clamp(StationaryAlpha, MinAlpha, MaxAlpha)})
		{
			const double Depth = StartDepth + DepthDelta * Alpha;
			const double CandidatePixels = (PerpendicularStart + PerpendicularDelta * Alpha).Length()
				/ FMath::Max(1.e-6, PixelScale.GetPixelSize(Depth));
			if (CandidatePixels < Pixels)
			{
				Pixels = CandidatePixels;
				Distance = Depth;
			}
		}
		if (Pixels <= LinkTolerancePixels)
		{
			FNavigationHoverHit Candidate = Segment.Value;
			Candidate.Distance = Distance;
			LinkHits.Emplace(Pixels, Candidate);
		}
	}
	FNavigationHoverHit LinkHit;
	double LinkHitPixels = DBL_MAX;
	for (const TPair<double, FNavigationHoverHit>& Candidate : LinkHits)
	{
		if (Candidate.Key < LinkHitPixels && Candidate.Value.Distance <= Hit.Distance + LinkDepthTolerance)
		{
			LinkHitPixels = Candidate.Key;
			LinkHit = Candidate.Value;
		}
	}
	if (OutPick)
	{
		*OutPick = FNavigationHoverPick();
		OutPick->Best = LinkHit;
		OutPick->BestPixels = LinkHitPixels;
		// A link's arc has several segments, so the runner-up must be another link to say what the pick competed with.
		for (const TPair<double, FNavigationHoverHit>& Candidate : LinkHits)
		{
			const FNavigationHoverHit& Other = Candidate.Value;
			const bool bSameLink = Other.NavDataId == LinkHit.NavDataId && Other.Tile == LinkHit.Tile && Other.LinkIndex == LinkHit.LinkIndex;
			if (!bSameLink && Candidate.Key < OutPick->RunnerUpPixels && Other.Distance <= Hit.Distance + LinkDepthTolerance)
			{
				OutPick->RunnerUpPixels = Candidate.Key;
				OutPick->RunnerUp = Other;
			}
		}
	}
	return LinkHit.NavDataId != 0 ? LinkHit : Hit;
}

void SNavigationViewportOverlay::ClearHover()
{
	bHasHit = false;
	bItemSelected = false;
	HoverCandidate = FNavigationHoverHit();
	HoverPolygons.Reset();
	PathfindingHover = FNavigationPathfindingHit();
	PathfindingHoverData.Reset();
	RowHover = FNavigationHoverHit();
	PublishHighlight();
}

SNavigationViewportOverlay::ECardTab SNavigationViewportOverlay::GetSelectedTab() const
{
	const ECardTab Selected = bLinkCard ? LinkTab : PolygonTab;
	if (bTabVisible[static_cast<int32>(Selected)])
	{
		return Selected;
	}

	return bLinkCard ? ECardTab::Link : ECardTab::Tile;
}

bool SNavigationViewportOverlay::GetViewCameraLocation(FVector& OutLocation) const
{
	const TSharedPtr<SLevelViewport> PinnedViewport = Viewport.Pin();
	FViewport* const ActiveViewport = PinnedViewport ? PinnedViewport->GetActiveViewport() : nullptr;
	if (!ActiveViewport)
	{
		return false;
	}

	const FIntPoint Size = ActiveViewport->GetSizeXY();
	bool bPlayerView = false;
	const ULocalPlayer* const Player = UE::Navigation::Rewind::GetPlayViewPlayer(*PinnedViewport, *ActiveViewport,
		FVector2D(Size.X * 0.5, Size.Y * 0.5), bPlayerView, false);
	if (bPlayerView)
	{
		FSceneViewProjectionData Projection;
		if (!Player || !Player->GetProjectionData(ActiveViewport, Projection))
		{
			return false;
		}

		OutLocation = Projection.ViewOrigin;
		return true;
	}

	OutLocation = PinnedViewport->GetLevelViewportClient().GetViewLocation();
	return true;
}

bool SNavigationViewportOverlay::GetHoverRay(SLevelViewport& LevelViewport, FViewport& ActiveViewport,
	const FVector2D& ScreenPosition, FVector& OutOrigin, FVector& OutDirection, FNavigationHoverPixelScale& OutPixelScale,
	bool& bOutPlayerView, FNavigationPathfindingPickView& OutPickView, bool bCrosshair) const
{
	double ProjectionScale = 0.;
	bool bPerspective = true;
	FVector2D PickPosition = ScreenPosition;
	// While playing, the viewport shows the player's camera; the level editor camera stays where it was before Play.
	const ULocalPlayer* const Player = UE::Navigation::Rewind::GetPlayViewPlayer(
		LevelViewport, ActiveViewport, ScreenPosition, bOutPlayerView, bCrosshair);
	if (bOutPlayerView)
	{
		FSceneViewProjectionData Projection;
		if (!Player || !Player->GetProjectionData(&ActiveViewport, Projection))
		{
			return false;
		}

		const APlayerController* const Controller = Player->GetPlayerController(nullptr);
		if (ActiveViewport.HasMouseCapture() && Controller && !Controller->ShouldShowMouseCursor())
		{
			const FIntRect Rect = Projection.GetConstrainedViewRect();
			PickPosition = FVector2D(Rect.Min) + FVector2D(Rect.Size()) * 0.5;
		}
		FSceneView::DeprojectScreenToWorld(PickPosition, Projection.GetConstrainedViewRect(),
			Projection.ComputeViewProjectionMatrix().InverseFast(), OutOrigin, OutDirection);
		ProjectionScale = Projection.ProjectionMatrix.M[0][0] * Projection.GetConstrainedViewRect().Width();
		bPerspective = Projection.IsPerspectiveProjection();
		if (bPerspective)
		{
			OutOrigin = Projection.ViewOrigin;
		}
		OutPickView.ViewProjection = Projection.ComputeViewProjectionMatrix();
		OutPickView.ViewRect = Projection.GetConstrainedViewRect();
	}
	else
	{
		FLevelEditorViewportClient& Client = LevelViewport.GetLevelViewportClient();
		FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(
			&ActiveViewport, Client.GetScene(), Client.EngineShowFlags).SetRealtimeUpdate(Client.IsRealtime()));
		FSceneView* const View = Client.CalcSceneView(&ViewFamily);
		if (!View)
		{
			return false;
		}

		View->DeprojectFVector2D(ScreenPosition, OutOrigin, OutDirection);
		ProjectionScale = View->ViewMatrices.GetViewToClip().M[0][0] * View->UnscaledViewRect.Width();
		bPerspective = View->IsPerspectiveProjection();
		if (bPerspective)
		{
			OutOrigin = View->ViewMatrices.GetViewOrigin();
		}
		OutPickView.ViewProjection = View->ViewMatrices.GetWorldToClip();
		OutPickView.ViewRect = View->UnscaledViewRect;
	}

	// A pixel spans 2 / (M[0][0] * width) of the view plane at unit depth, or of the ortho view width.
	OutPixelScale = FNavigationHoverPixelScale();
	OutPickView.Pointer = PickPosition;
	if (ProjectionScale > 0. && bPerspective)
	{
		OutPixelScale.PerDistance = 2. / ProjectionScale;
	}
	else if (ProjectionScale > 0.)
	{
		OutPixelScale.Constant = 2. / ProjectionScale;
	}
	return true;
}

const FNavigationViewportPickCache::FResult* FNavigationViewportPickCache::Find(const FKey& Key) const
{
	return CachedKey.IsSet() && CachedKey.GetValue() == Key ? &CachedResult : nullptr;
}

void FNavigationViewportPickCache::Store(const FKey& Key, FResult Result)
{
	CachedKey = Key;
	CachedResult = MoveTemp(Result);
}

bool SNavigationViewportOverlay::UpdatePointerPick(SLevelViewport& LevelViewport, FViewport& ActiveViewport,
	const FNavigationHoverPointer& Pointer, const FNavigationCursorState& State)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_ViewportPick);
	UE::Navigation::Rewind::Perf::FScope PerfScope(UE::Navigation::Rewind::Perf::ESlot::ViewportPick);
	FNavigationPathfindingViewModel& PathfindingView = Model->GetPathfindingViewModel();
	ViewportPreview = {};
	ON_SCOPE_EXIT
	{
		PathfindingView.UpdatePreview(ViewportPreview, &ViewportPreview);
	};
	PathfindingHover = {};
	PathfindingHoverData.Reset();
	HoverCandidate = {};
	FVector Origin;
	FVector Direction;
	FNavigationHoverPixelScale PixelScale;
	FNavigationPathfindingPickView PickView;
	if (!GetHoverRay(LevelViewport, ActiveViewport, Pointer.Position, Origin, Direction,
		PixelScale, bHoverPlayerView, PickView, Pointer.bCrosshair))
	{
		return false;
	}

	const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
	FNavigationViewportPickCache::FKey PickKey;
	PickKey.Generation = Model->GetSessionGeneration();
	PickKey.StateRevision = Model->StateModel.GetRevision();
	PickKey.PathfindingRevision = Model->PathfindingRevision;
	PickKey.SelectionRevision = PathfindingView.SelectionRevision;
	PickKey.EligibleMeshesRevision = Model->EligibleMeshesRevision;
	PickKey.WorldId = Model->SelectedWorldId;
	PickKey.NavDataId = Model->SelectedObjectId.GetMainId();
	PickKey.QueryId = Model->SelectedPathfindingQueryId;
	PickKey.Time = State.Time;
	// While recording is live, every frame changes the recorded revisions, so the pick is redone at a fixed rate.
	const IRewindDebugger* const PickDebugger = IRewindDebugger::Instance();
	const TSharedPtr<const TraceServices::IAnalysisSession> PickSession = PickDebugger ? PickDebugger->GetAnalysisSessionAsShared() : nullptr;
	if (PickSession && !PickSession->IsAnalysisComplete() && UE::Navigation::Rewind::GLiveCardRefreshSeconds > 0.f)
	{
		PickKey.StateRevision = 0;
		PickKey.PathfindingRevision = 0;
		PickKey.Time = 0.;
		PickKey.LiveEpoch = 1 + static_cast<int64>(FPlatformTime::Seconds() / UE::Navigation::Rewind::GLiveReadSeconds);
	}
	PickKey.Origin = Origin;
	PickKey.Direction = Direction;
	PickKey.ViewProjection = PickView.ViewProjection;
	PickKey.ViewRect = PickView.ViewRect;
	PickKey.Pointer = PickView.Pointer;
	PickKey.PixelConstant = PixelScale.Constant;
	PickKey.PixelPerDistance = PixelScale.PerDistance;
	PickKey.Opacity = Settings->OverlayOpacity;
	PickKey.ZOffset = Settings->DrawZOffset;
	PickKey.Hold = Settings->RebuiltTileHold;
	PickKey.Overlays = Settings->Overlays;
	PickKey.bSelectedOnly = Settings->bDrawOnlySelectedNavmesh;
	const double DrawDistance = FNavigationDrawRange::GetConfiguredDistance();
	PickKey.DrawDistance = DrawDistance;
	HoverPointer = Pointer.Position;
	HoverRayOrigin = Origin;
	HoverRayDirection = Direction;
	HoverViewportSize = ActiveViewport.GetSizeXY();
	// A pathfind label sits beside its marker; clicking it selects the same point as clicking the marker.
	const auto ApplyLabelPick = [this, &Pointer, &ActiveViewport, &PathfindingView, &State, Settings]()
	{
		FIntPoint LabelViewSize;
		const TArray<FNavigationPlacedLabel>& PlacedLabels = FNavigationRewindLabelHelper::GetPlacedLabels(&ActiveViewport,
			LabelViewSize);
		FNavigationPathfindingTarget LabelTarget;
		if (Pointer.bCrosshair || LabelViewSize != ActiveViewport.GetSizeXY()
			|| !FNavigationRewindLabelHelper::FindLabelAt(PlacedLabels, Pointer.Position, LabelTarget)
			|| LabelTarget.Query != PathfindingView.SelectedQuery)
		{
			return;
		}

		if (!PathfindingHoverData && Model->SelectedWorldId)
		{
			PathfindingHoverData = PathfindingView.GetDrawData(Model->SelectedWorldId, Settings->DrawZOffset);
		}

		PathfindingHover = FNavigationPathfindingHit();
		PathfindingHover.Target = LabelTarget;
		PathfindingHover.bHit = true;
		PathfindingHover.Distance = 0.;
		PathfindingHover.Pixels = 0.;
		PathfindingHover.Candidates = 1;
		ViewportPreview = LabelTarget;
	};
	if (const FNavigationViewportPickCache::FResult* const Cached = PickCache.Find(PickKey))
	{
		HoverCandidate = Cached->Hit;
		HoverPick = Cached->Pick;
		PathfindingHover = Cached->PathfindingHit;
		PathfindingHoverData = Cached->PathfindingData;
		HoverPolygons = Cached->Polygons;
		ViewportPreview = PathfindingHover.Target;
		ApplyLabelPick();

		return true;
	}

	TArray<uint64> NavDataIds;
	for (const uint64 NavDataId : Model->GetEligibleMeshIds())
	{
		if (!Settings->bDrawOnlySelectedNavmesh || Model->SelectedObjectId.GetMainId() == 0
			|| Model->SelectedObjectId.GetMainId() == NavDataId)
		{
			NavDataIds.Add(NavDataId);
		}
	}
	// The drawing covers the camera's whole cell, so the pick uses that range, around the camera and not the pixel's ray origin.
	FNavigationDrawRange DrawRange;
	FVector CameraLocation = FVector::ZeroVector;
	if (DrawDistance > 0. && GetViewCameraLocation(CameraLocation))
	{
		double TileSize = 0.;
		for (const uint64 NavDataId : NavDataIds)
		{
			const FNavigationCursorMesh* const DrawnMesh = State.Meshes.Find(NavDataId);
			if (DrawnMesh && !DrawnMesh->bRemoved)
			{
				TileSize = DrawnMesh->TileGrid.IsSet() && DrawnMesh->TileGrid->IsValid() ? DrawnMesh->TileGrid->TileSize : 0.;
				break;
			}
		}
		DrawRange = FNavigationDrawRange::FromCamera(CameraLocation, FNavigationDrawRange::GetCellSize(TileSize), DrawDistance);
	}
	const FNavigationHoverHit Hit = Settings->OverlayOpacity > 0. ? HitTest(State, NavDataIds, Origin, Direction,
		Settings->DrawZOffset, Settings->Overlays, Settings->RebuiltTileHold, PixelScale, &HoverPick, &PickView, DrawRange) : FNavigationHoverHit();
	HoverCandidate = Hit;
	if (Settings->OverlayOpacity > 0. && Model->SelectedWorldId)
	{
		PathfindingHoverData = PathfindingView.GetDrawData(Model->SelectedWorldId, Settings->DrawZOffset);
		if (PathfindingHoverData)
		{
			PathfindingHover = PathfindingHoverData->Pick(Origin, Direction,
				PixelScale.Constant, PixelScale.PerDistance, Hit.Distance, &PickView,
				&Model->GetPathfindingViewModel().SelectedItem);
			if (PathfindingHover.Target.Query.QueryId)
			{
				ViewportPreview = PathfindingHover.Target;
			}
		}
	}
	const FNavigationCursorMesh* const HoverMesh = State.Meshes.Find(Hit.NavDataId);
	const FNavigationCursorTile* const HoverTile = HoverMesh ? HoverMesh->Tiles.Find(Hit.Tile) : nullptr;
	HoverPolygons = HoverTile && HoverTile->HasCurrentPolygons() ? HoverTile->Polygons : nullptr;
	FNavigationViewportPickCache::FResult Result;
	Result.Hit = HoverCandidate;
	Result.Pick = HoverPick;
	Result.PathfindingHit = PathfindingHover;
	Result.PathfindingData = PathfindingHoverData;
	Result.Polygons = HoverPolygons;
	PickCache.Store(PickKey, MoveTemp(Result));
	ApplyLabelPick();

	return true;
}

void SNavigationViewportOverlay::Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_ViewportTick);
	UE::Navigation::Rewind::Perf::FScope PerfScope(UE::Navigation::Rewind::Perf::ESlot::ViewportTick);
	FNavigationRewindCallbackScope CallbackScope(
		FNavigationRewindCallbackScope::ECallback::ViewportTick);
	SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
	// SButton has no style attribute, so the recording style is swapped in when recording starts or stops.
	const bool bRecording = IsRecordingPolygons();
	if (RecordButton && bRecording != bRecordButtonRecording)
	{
		bRecordButtonRecording = bRecording;
		RecordButton->SetButtonStyle(bRecording ? &UE::Navigation::Rewind::GetRecordingButtonStyle()
			: &FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button"));
	}
	FNavigationPathfindingViewModel& PathfindingView = Model->GetPathfindingViewModel();
	bool bPointerPicked = false;
	ON_SCOPE_EXIT
	{
		// The card paints after this tick, so its hosted panel must already be the selected tab's.
		SyncTabHost();
		if (CardBuilds != PreparedCardBuilds)
		{
			// New rows have no desired size and their bound attributes are not evaluated yet. Preparing them now makes
			// the first painted frame of a rebuilt card already laid out.
			PreparedCardBuilds = CardBuilds;
			UE::Navigation::Rewind::Perf::FScope PrepassScope(UE::Navigation::Rewind::Perf::ESlot::ViewportPrepass);
			Inspector->SlatePrepass(GetPrepassLayoutScaleMultiplier());
		}
		if (!bPointerPicked)
		{
			PathfindingView.UpdatePreview({}, &ViewportPreview);
			ViewportPreview = {};
		}
	};
	ViewportWidth = Geometry.GetLocalSize().X;
	ViewportHeight = Geometry.GetLocalSize().Y;
	PathfindingHover = FNavigationPathfindingHit();
	PathfindingHoverData.Reset();
	const TSharedPtr<SLevelViewport> PinnedViewport = Viewport.Pin();
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	FViewport* const ActiveViewport = PinnedViewport ? PinnedViewport->GetActiveViewport() : nullptr;
	if (!IsCurrentSession())
	{
		ClearHover();
		return;
	}

	if (!PinnedViewport || !Debugger || !ActiveViewport)
	{
		// A viewport that has no active surface for a moment is not a reason to drop a pin.
		if (!bItemSelected)
		{
			ClearHover();
		}

		return;
	}

	if (!GetDefault<UNavigationRewindSettings>()->bShowNavigation)
	{
		HoverCandidate = FNavigationHoverHit();
		if (!bItemSelected)
		{
			ClearHover();
		}

		return;
	}

	if (!IsHoverCurrent())
	{
		ClearHover();
		HoverGeneration = Model->GetSessionGeneration();
		HoverWorldRevision = Model->WorldSelectionRevision;
		HoverWorldId = Model->SelectedWorldId;
		HoverEligibleRevision = Model->EligibleMeshesRevision;
		HoverSelection = Model->SelectedObjectId;
	}
	UpdatePathfindInspector();

	// An Events row asked for its tile to be pinned, as if it had been clicked here.
	const FNavigationPinRequest& PinRequest = Model->PinRequest;
	if (PinRequest.Id != HandledPinRequest)
	{
		HandledPinRequest = PinRequest.Id;
		if (PinRequest.SessionGeneration == Model->GetSessionGeneration() && PinRequest.NavDataId != 0)
		{
			SelectHit(FNavigationHoverHit{PinRequest.NavDataId, PinRequest.Tile, INDEX_NONE, INDEX_NONE});
			RowHover = FNavigationHoverHit();
			PublishHighlight();
		}
	}

	// The game hides its cursor through the player controller; the play viewport keeps reporting a visible cursor.
	bool bPlayerView = false;
	const ULocalPlayer* const Player = UE::Navigation::Rewind::GetPlayViewPlayer(*PinnedViewport, *ActiveViewport,
		FVector2D(ActiveViewport->GetMouseX(), ActiveViewport->GetMouseY()), bPlayerView);
	const APlayerController* const Controller = Player ? Player->GetPlayerController(nullptr) : nullptr;
	bHoverMouseCaptured = ActiveViewport->HasMouseCapture();
	bHoverCursorFromPlayer = Controller != nullptr;
	bHoverCursorVisible = Controller ? Controller->ShouldShowMouseCursor() : ActiveViewport->IsCursorVisible();
	const FNavigationHoverPointer Pointer = GetHoverPointer(bHoverMouseCaptured, bHoverCursorVisible,
		ActiveViewport->GetSizeXY(), FIntPoint(ActiveViewport->GetMouseX(), ActiveViewport->GetMouseY()));
	bHoverCrosshair = Pointer.bCrosshair;

	const FNavigationCursorState& State = CursorStateCache.ReadAt(Model->StateModel,
		Model->GetSessionGeneration(), Debugger->GetScrubTime(), 1.);
	if (bItemSelected && !PathfindingView.bQueryDetails && !HoldsCardCapture())
	{
		UE::Navigation::Rewind::Perf::FScope SelectedScope(UE::Navigation::Rewind::Perf::ESlot::ViewportSelected);
		const FNavigationCursorMesh* const Mesh = State.Meshes.Find(LastHit.NavDataId);
		const FNavigationCursorTile* const Tile = Mesh ? Mesh->Tiles.Find(LastHit.Tile) : nullptr;
		RefreshSelectedLink(State);

		// The selection stays while the tile does not exist at the cursor time; the card and the highlight return with it.
		bHasHit = Tile != nullptr;
		PublishHighlight();
		if (Tile)
		{
			UpdateCard(LastHit, State);
		}
	}

	if (!Pointer.bCrosshair)
	{
		// The hit stays while the cursor is over the card, but the card still follows the cursor time. While one of its
		// controls holds the mouse, the card keeps its widgets until the press ends.
		if (IsCardUnderCursor())
		{
			if (bItemSelected)
			{
				HoverCandidate = FNavigationHoverHit();
				PublishHighlight();
				return;
			}

			const FNavigationCursorMesh* const Mesh = State.Meshes.Find(LastHit.NavDataId);
			if (!Mesh || !Mesh->Tiles.Contains(LastHit.Tile))
			{
				ClearHover();
			}
			else if (!HoldsCardCapture())
			{
				UpdateCard(LastHit, State);
			}
			return;
		}
		if (!Geometry.IsUnderLocation(FSlateApplication::Get().GetCursorPos()))
		{
			HoverCandidate = FNavigationHoverHit();
			PublishHighlight();
			if (!bItemSelected)
			{
				ClearHover();
			}

			return;
		}
	}

	bPointerPicked = true;
	if (!UpdatePointerPick(*PinnedViewport, *ActiveViewport, Pointer, State))
	{
		PublishHighlight();
		if (!bItemSelected)
		{
			ClearHover();
		}
		return;
	}

	const FNavigationHoverHit Hit = HoverCandidate;
	const FVector Origin = HoverRayOrigin;
	const FVector Direction = HoverRayDirection;
	if (bItemSelected)
	{
		PublishHighlight();
		return;
	}

	if (PathfindingView.bQueryDetails)
	{
		return;
	}

	bHasHit = Hit.NavDataId != 0;
	LastHit = Hit;
	HoverPoint = bHasHit ? Origin + Direction * Hit.Distance : FVector::ZeroVector;
	PublishHighlight();
	if (bHasHit)
	{
		UpdateCard(Hit, State);
	}
}

TAttribute<float> SNavigationViewportOverlay::GetCardWrapWidth(float ReservedWidth) const
{
	// Wrapping at an explicit width does not depend on a painted frame, unlike AutoWrapText, so a card rebuilt every
	// frame still gets its final row heights at once.
	return TAttribute<float>::CreateLambda([this, ReservedWidth]()
	{
		return FMath::Max(60.f, UE::Navigation::Rewind::GetCardWidth(ViewportWidth) - ReservedWidth);
	});
}

TSharedRef<SWidget> SNavigationViewportOverlay::MakeKeyValue(const FText& Key, const FString& Value) const
{
	using namespace UE::Navigation::Rewind;
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SBox).WidthOverride(118.f)[SNew(STextBlock).Text(Key).ColorAndOpacity(DimTextColor)]
		]
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[SNew(STextBlock).Text(FText::FromString(Value)).WrapTextAt(GetCardWrapWidth(170.f))];
}

TSharedRef<SWidget> SNavigationViewportOverlay::MakeCardList(const TArray<TSharedRef<SWidget>>& Rows) const
{
	TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
	for (const TSharedRef<SWidget>& Row : Rows)
	{
		List->AddSlot().AutoHeight().Padding(0.f, 2.f)[Row];
	}
	return List;
}

void SNavigationViewportOverlay::UpdateInspector(const FNavigationHoverHit& Hit, const FNavigationCursorState& State)
{
	using namespace UE::Navigation::Rewind;
	Perf::FScope CardScope(Perf::ESlot::ViewportCard);
	const FNavigationCursorMesh& Mesh = State.Meshes.FindChecked(Hit.NavDataId);
	const FNavigationCursorTile& Tile = Mesh.Tiles.FindChecked(Hit.Tile);
	const FNavigationRecordedMesh* const RecordedMesh = Model->FindMesh(RewindDebugger::FObjectId(Hit.NavDataId));
	const FNavigationTilePolygons* const Polygons = Tile.HasCurrentPolygons()
		&& Mesh.IsTileGeometryVisible(Hit.Tile) ? Tile.Polygons.Get() : nullptr;
	const FNavigationRecordedLink* const Link = Polygons && Polygons->Links.IsValidIndex(Hit.LinkIndex) ? &Polygons->Links[Hit.LinkIndex] : nullptr;
	const bool bPolygon = !Link && Polygons && Polygons->Areas.IsValidIndex(Hit.PolygonIndex);

	bLinkCard = Hit.LinkIndex != INDEX_NONE;
	CardTime = State.Time;
	NavmeshChip = FText::GetEmpty();
	if (Link)
	{
		Title = Link->bBidirectional ? LOCTEXT("LinkBoth", "Navigation link, both ways") : LOCTEXT("LinkOne", "Navigation link, one way");
	}
	else
	{
		Title = FText::Format(bPolygon ? LOCTEXT("PolygonTitle", "Navmesh polygon, tile ({0}, {1})") :
			LOCTEXT("TileTitle", "Navmesh tile ({0}, {1})"), Hit.Tile.X, Hit.Tile.Y);
	}

	const double Age = State.Time - Tile.StateTime;
	if (Tile.State == ENavigationTileState::Queued)
	{
		StateWord = LOCTEXT("StateWaiting", "Waiting");
		StateColor = FLinearColor(1.f, 0.84f, 0.42f);
		StateAge = FText::FromString(FString::Printf(TEXT("for %.2f s%s"), Age,
			Tile.bQueuedByInvoker ? TEXT(", queued by a navigation invoker") : TEXT("")));
	}
	else if (Tile.State == ENavigationTileState::Running)
	{
		StateWord = LOCTEXT("StateRebuilding", "Rebuilding");
		StateColor = FLinearColor(0.56f, 0.72f, 1.f);
		StateAge = FText::FromString(FString::Printf(TEXT("for %.2f s"), Age));
	}
	else if (Tile.LastRebuilt != -DBL_MAX)
	{
		StateWord = LOCTEXT("StateRebuilt", "Rebuilt");
		StateColor = FLinearColor(0.55f, 0.89f, 0.62f);
		StateAge = FText::FromString(FormatCardAge(State.Time, Tile.LastRebuilt));
	}
	else
	{
		StateWord = LOCTEXT("StateNone", "Not rebuilt");
		StateColor = DimTextColor;
		StateAge = LOCTEXT("StateNoneAge", "in this recording");
	}

	TArray<FNavigationDirtySourceSummary> Sources;
	const double WindowBegin = State.Time - GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds;
	TArray<const FNavigationActiveIssue*> Issues;
	CardIssueTargets.Reset();
	if (!Link)
	{
		Sources = Mesh.GetDirtySources(&Hit.Tile, Tile.Bounds, State.Time, WindowBegin);
		for (const TPair<FString, FNavigationActiveIssue>& Entry : Mesh.IssueDetails)
		{
			const FNavigationActiveIssue& Issue = Entry.Value;
			if (Issue.Time < WindowBegin || Issue.Time > State.Time)
			{
				continue;
			}
			const bool bThisTile = Issue.Tile.IsSet() && Issue.Tile->X == Hit.Tile.X && Issue.Tile->Y == Hit.Tile.Y;
			const bool bThisSource = !Issue.Source.IsEmpty() && Sources.ContainsByPredicate([&Issue](const FNavigationDirtySourceSummary& Source)
			{
				return Source.Source == Issue.Source;
			});
			if (bThisTile || bThisSource)
			{
				Issues.Add(&Issue);
			}
		}
		Issues.StableSort([](const FNavigationActiveIssue& Left, const FNavigationActiveIssue& Right)
		{
			return Left.Time > Right.Time;
		});
		for (const FNavigationActiveIssue* const Issue : Issues)
		{
			FNavigationFocusTarget& Target = CardIssueTargets.AddDefaulted_GetRef();
			Target.Time = Issue->Time;
			Target.Bounds = Mesh.GetIssueBounds(*Issue);
			Target.WorldId = RecordedMesh ? RecordedMesh->WorldId : 0;
		}
	}
	// Pathfind issues belong to queries, not to a polygon or tile, so the card leaves them to the navigation details panel.
	IssueCount = Issues.Num();

	const bool bInWindow = IsInViewerWindow(Mesh, Hit.Tile);
	FNavigationCursorTile DisplayTile = Tile;
	TArray<FNavigationBuildBar> Builds;
	Model->StateModel.GetTileBuilds(Hit.NavDataId, Hit.Tile, WindowBegin, State.Time, Builds);
	DisplayTile.Rebuilds = Builds.Num();
	DisplayTile.TotalBuildMilliseconds = 0.;
	DisplayTile.MaxBuildMilliseconds = 0.;
	DisplayTile.RecentBuildMilliseconds.Reset();
	for (const FNavigationBuildBar& Build : Builds)
	{
		DisplayTile.TotalBuildMilliseconds += Build.BuildMilliseconds;
		DisplayTile.MaxBuildMilliseconds = FMath::Max(DisplayTile.MaxBuildMilliseconds, Build.BuildMilliseconds);
		DisplayTile.BuildMilliseconds = Build.BuildMilliseconds;
		DisplayTile.RecentBuildMilliseconds.Add(Build.BuildMilliseconds);
	}
	if (DisplayTile.RecentBuildMilliseconds.Num() > FNavigationCursorTile::RecentBuildLimit)
	{
		DisplayTile.RecentBuildMilliseconds.RemoveAt(0,
			DisplayTile.RecentBuildMilliseconds.Num() - FNavigationCursorTile::RecentBuildLimit);
	}
	if (DisplayTile.Rebuilds == 0)
	{
		DisplayTile.LastWait = -1.;
	}
	TArray<FNavigationConnection> Connections = Link ? Mesh.GetLinkConnections(*Link) :
		bPolygon ? Mesh.GetPolygonConnections(Hit.Tile, Hit.PolygonIndex) : TArray<FNavigationConnection>();
	FNavigationPathfindingViewModel& Pathfind = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = Pathfind.FindQuery(Pathfind.SelectedQuery);
	FNavigationCursorState QueryState;
	if (Query)
	{
		Model->StateModel.ReadAt(Query->RecordingTime, 1., QueryState);
	}
	const FNavigationCursorMesh* const QueryMesh = QueryState.Meshes.Find(Hit.NavDataId);
	const FNavigationCursorTile* const QueryTile = QueryMesh ? QueryMesh->Tiles.Find(Hit.Tile) : nullptr;
	const uint64 ItemId = Link ? Link->Id : bPolygon ? Polygons->PolyRefBase + Hit.PolygonIndex : 0;
	bool bMember = false;
	if (Query)
	{
		if (Link)
		{
			TArray<UE::Navigation::FPathfindingPoint> UnpackedPoints;
			const TConstArrayView<UE::Navigation::FPathfindingPoint> QueryPoints = Query->IsPointsPacked()
				? (UE::Navigation::UnpackPathfindingPoints(*Query, UnpackedPoints), TConstArrayView<UE::Navigation::FPathfindingPoint>(UnpackedPoints))
				: TConstArrayView<UE::Navigation::FPathfindingPoint>(Query->Points);
			for (const UE::Navigation::FPathfindingPoint& Point : QueryPoints)
			{
				if (Point.Link == ItemId && (Point.Link || FNavMeshNodeFlags(Point.Flags).IsNavLink()))
				{
					bMember = true;
					break;
				}
			}
		}
		else
		{
			bMember = UE::Navigation::FindPathfindingCorridorIndex(Query->Diagnostics, ItemId) != INDEX_NONE;
		}
	}
	const bool bQueryVisible = Query && FNavigationPathfindingViewModel::IsRecordingVisible(Query->RecordingTime, State.Time);
	if (bQueryVisible && Polygons && (Link || bPolygon) && RecordedMesh
		&& RecordedMesh->WorldId == Pathfind.ResolveWorld(*Query) && bMember &&
		QueryTile && QueryTile->HasCurrentPolygons() && (QueryTile->Polygons.Get() == Polygons ||
			(Polygons->ContentHash != 0 && QueryTile->Polygons->ContentHash == Polygons->ContentHash)) && QueryTile->LastRebuilt == Tile.LastRebuilt &&
		Pathfind.ResolveNavmesh(*Query) == Hit.NavDataId && (Link || bPolygon))
	{
		TArray<FNavigationPathfindingSegment> Segments;
		Model->BuildPathfindingSegments(Query->Id, Segments);
		FNavigationPathfindingTarget Target{Pathfind.SelectedQuery,
			Link ? ENavigationPathfindingTargetKind::Link : ENavigationPathfindingTargetKind::Polygon,
			Link ? Link->Id : Polygons->PolyRefBase + Hit.PolygonIndex};
		if (Link)
		{
			Target.SetLinkInstance(*Link);
			if (bPathfindingGeometryCard)
			{
				Target.TraversalPointIndex = Pathfind.SelectedItem.TraversalPointIndex;
			}
		}
		Connections = Mesh.GetConnections(Target, *Query, Segments);
	}

	// Everything the tab widgets show as fixed text. Ages, counts and rebuild progress are read through attributes, so
	// a cursor move or a new recorded event does not rebuild the card under the mouse.
	uint32 Key = HashCombineFast(GetTypeHash(Hit.NavDataId), GetTypeHash(Hit.Tile));
	Key = HashCombineFast(Key, GetTypeHash(Hit.PolygonIndex));
	Key = HashCombineFast(Key, GetTypeHash(Hit.LinkIndex));
	Key = HashCombineFast(Key, GetTypeHash(Polygons));
	Key = HashCombineFast(Key, GetTypeHash(DisplayTile.Rebuilds));
	Key = HashCombineFast(Key, GetTypeHash(DisplayTile.TotalBuildMilliseconds));
	Key = HashCombineFast(Key, GetTypeHash(DisplayTile.MaxBuildMilliseconds));
	Key = HashCombineFast(Key, GetTypeHash(DisplayTile.BuildMilliseconds));
	for (const double Duration : DisplayTile.RecentBuildMilliseconds)
	{
		Key = HashCombineFast(Key, GetTypeHash(Duration));
	}
	Key = HashCombineFast(Key, GetTypeHash(Tile.LastWait));
	Key = HashCombineFast(Key, GetTypeHash(bInWindow));
	Key = HashCombineFast(Key, GetTypeHash(bQueryVisible));
	Key = HashCombineFast(Key, GetTypeHash(bPathfindingGeometryCard));
	// Source names are the Outliner's labels in the shown world, so a world change must rebuild the rows.
	Key = HashCombineFast(Key, GetTypeHash(Model->SelectedWorldId));
	for (const FNavigationConnection& Connection : Connections)
	{
		Key = HashCombineFast(Key, GetTypeHash(Connection.Tile));
		Key = HashCombineFast(Key, GetTypeHash(Connection.PolygonIndex));
		Key = HashCombineFast(Key, GetTypeHash(Connection.LinkIndex));
		Key = HashCombineFast(Key, GetTypeHash(Connection.SharedEdgeLength));
		const FNavigationCursorTile* const ConnectedTile = Mesh.Tiles.Find(Connection.Tile);
		Key = HashCombineFast(Key, GetTypeHash(ConnectedTile ? ConnectedTile->Polygons.Get() : nullptr));
	}
	Key = HashCombineFast(Key, GetTypeHash(bItemSelected));
	Key = HashCombineFast(Key, GetTypeHash(Model->GetPathfindingViewModel().SelectionRevision));
	bool bFollowingTail = false;
	const int64 LiveEpoch = GetLiveCardEpoch(State.Time, bFollowingTail);
	// During live recording the revisions and the pathfind list change every frame, so the card follows them at the refresh rate.
	Key = HashCombineFast(Key, GetTypeHash(LiveEpoch != 0 ? uint64(0) : Model->PathfindingRevision));
	Key = HashCombineFast(Key, GetTypeHash(LiveEpoch != 0 ? uint64(0) : Model->StateModel.GetRevision()));
	Key = HashCombineFast(Key, GetTypeHash(LiveEpoch));
	FNavigationPathfindingScope CardQueryScope;
	CardQueryScope.WorldId = Model->SelectedWorldId;
	CardQueryScope.NavmeshObjectId = LastHit.NavDataId;
	CardQueryScope.End = State.Time;

	IRewindDebugger* const ContextDebugger = IRewindDebugger::Instance();
	if (ContextDebugger)
	{
		const TRange<double> Range = ContextDebugger->GetCurrentViewRange();
		CardQueryScope.Begin = Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX;
		CardQueryScope.End = FMath::Min(CardQueryScope.End, Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX);
		if (LiveEpoch == 0)
		{
			Key = HashCombineFast(Key, GetTypeHash(Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX));
			Key = HashCombineFast(Key, GetTypeHash(Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX));
		}
	}
	TArray<FNavigationPathfindingViewModel::FQueryPtr> CardQueries;
	Model->GetPathfindingViewModel().ReadQueries(CardQueryScope, CardQueries);
	for (const FNavigationPathfindingViewModel::FQueryPtr& CardQuery : CardQueries)
	{
		if (LiveEpoch == 0)
		{
			Key = HashCombineFast(Key, GetTypeHash(CardQuery->Id));
		}
	}

	for (const TPair<uint8, FString>& AreaClass : Mesh.AreaClasses)
	{
		Key = HashCombineFast(Key, GetTypeHash(AreaClass.Key));
		Key = HashCombineFast(Key, GetTypeHash(AreaClass.Value));
	}
	Key = HashCombineFast(Key, GetTypeHash(Mesh.AgentName));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.NavDataClass));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.AgentRadius));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.AgentHeight));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.AgentStepHeight));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.CellSize));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.CellHeight));
	Key = HashCombineFast(Key, GetTypeHash(Mesh.TileGrid.IsSet() ? Mesh.TileGrid->TileSize : 0.));
	for (const FNavigationDirtySourceSummary& Source : Sources)
	{
		Key = HashCombineFast(Key, GetTypeHash(Source.Source));
		Key = HashCombineFast(Key, GetTypeHash(Source.SourcePath));
		Key = HashCombineFast(Key, GetTypeHash(Source.bSpawnedAtRuntime));
	}
	for (const FNavigationActiveIssue* const Issue : Issues)
	{
		Key = HashCombineFast(Key, GetTypeHash(FNavigationStateModel::GetIssueTitle(Issue->Rule)));
		Key = HashCombineFast(Key, GetTypeHash(Issue->Time));
		Key = HashCombineFast(Key, GetTypeHash(Issue->Message));
		Key = HashCombineFast(Key, GetTypeHash(Issue->Fix));
		Key = HashCombineFast(Key, GetTypeHash(Issue->SourcePath));
	}

	if (Key == CardContentKey && CardSources.Num() == Sources.Num())
	{
		for (int32 Index = 0; Index < Sources.Num(); ++Index)
		{
			*CardSources[Index] = MoveTemp(Sources[Index]);
		}
		return;
	}

	CardContentKey = Key;
	RowHover = FNavigationHoverHit();
	++CardBuilds;
	CardSources.Reset();
	for (FNavigationDirtySourceSummary& Source : Sources)
	{
		CardSources.Add(MakeShared<FNavigationDirtySourceSummary>(MoveTemp(Source)));
	}
	{
		FNavigationPathfindingViewModel& ConnectionView = Model->GetPathfindingViewModel();
		ConnectionView.ClearPreview(ConnectionView.HoveredItem, this);
		RowHover = FNavigationHoverHit();
	}
	for (int32 Index = 0; Index < CardTabCount; ++Index)
	{
		TabPanels[Index]->ClearChildren();
		EngineDetailsPanels[Index].Reset();
	}
	for (bool& bVisible : bTabVisible)
	{
		bVisible = false;
	}
	for (const ECardTab Tab : GetCardTabs(bLinkCard, bPolygon, Model->GetPathfindingViewModel().SelectedQuery.QueryId != 0))
	{
		bTabVisible[static_cast<int32>(Tab)] = true;
	}


	AreaChip = FText();
	if (Link)
	{
		FillLinkTab(*Link);
	}

	if (Link || bPolygon)
	{
		FillConnectionsTab(Mesh, Connections);

		const FHistoricalItemMetadata Metadata = ReadHistoricalItemMetadata(bPathfindingGeometryCard ? Query.Get() : nullptr,
			*Polygons, Hit.PolygonIndex, Hit.LinkIndex, Pathfind.SelectedItem.TraversalPointIndex);
		FillAreaTab(Mesh, Metadata, bPolygon ? Polygons : nullptr, Hit.PolygonIndex);
		FillAgentRow(Mesh);
	}
	if (!Link)
	{
		FillIssuesTab(Issues);
		FillTileTab(DisplayTile, bInWindow);
		FillNavmeshTab(Mesh);
	}
	if (!Link)
	{
		FillDirtyTab();
		TabLabels[static_cast<int32>(ECardTab::Dirty)] = FText::Format(LOCTEXT("DirtyTab", "Dirty ({0})"), CardSources.Num());
		TabLabels[static_cast<int32>(ECardTab::Issues)] = FText::Format(LOCTEXT("IssuesTab", "Issues ({0})"), IssueCount);
	}

	TabLabels[static_cast<int32>(ECardTab::Polygon)] = LOCTEXT("PolygonTab", "Polygon");
	TabLabels[static_cast<int32>(ECardTab::Pathfind)] = LOCTEXT("PathfindTab", "Pathfind");
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	FillPathfindTab(Debugger ? Debugger->GetScrubTime() : DBL_MAX);
	bTabVisible[static_cast<int32>(ECardTab::Pathfind)] =
		TabPanels[static_cast<int32>(ECardTab::Pathfind)]->NumSlots() != 0;
	TabLabels[static_cast<int32>(ECardTab::Tile)] = LOCTEXT("TileTab", "Tile");
	TabLabels[static_cast<int32>(ECardTab::Link)] = LOCTEXT("LinkTab", "Link");
	HeaderActions->ClearChildren();
	// The Connections, Dirty and Issues rows keep their own Focus buttons; the header only selects a link's owner.
	HeaderActions->AddSlot().AutoWidth()
	[
		FNavigationObjectResolver::MakeSourceActions(TOptional<double>(), FBox(ForceInit),
			Link ? Link->OwnerPath : FString(), false, Link && !Link->bGenerated, false)
	];
}

SVerticalBox& SNavigationViewportOverlay::GetEngineDetailsPanel(ECardTab Tab)
{
	const int32 Index = static_cast<int32>(Tab);
	if (!EngineDetailsPanels[Index])
	{
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		EngineDetailsPanels[Index] = Content;
		TabPanels[Index]->AddSlot().AutoHeight().Padding(0.f, 4.f)
		[SNew(SNavigationDisclosure).Heading(LOCTEXT("EngineDetails", "Engine details"))[Content]];
	}

	return *EngineDetailsPanels[Index];
}

void SNavigationViewportOverlay::FillAgentRow(const FNavigationCursorMesh& Mesh)
{
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = GetEngineDetailsPanel(bLinkCard ? ECardTab::Link : ECardTab::Polygon);
	FString Agent = FString::Printf(TEXT("%s: radius %g cm, height %g cm"), *Mesh.AgentName, Mesh.AgentRadius, Mesh.AgentHeight);
	if (Mesh.AgentStepHeight > 0.)
	{
		Agent += FString::Printf(TEXT(", step %g cm"), Mesh.AgentStepHeight);
	}

	Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("AgentSize", "Navmesh"), Agent)];
}

void SNavigationViewportOverlay::FillNavmeshTab(const FNavigationCursorMesh& Mesh)
{
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = GetEngineDetailsPanel(ECardTab::Tile);
	if (Mesh.TileGrid.IsSet())
	{
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("TileSize", "Tile size"),
			FString::Printf(TEXT("%.2f m, layer %d"), Mesh.TileGrid->TileSize / 100., LastHit.Tile.Layer))];
	}
	else
	{
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("TileSize", "Tile size"),
			FString::Printf(TEXT("Not recorded, layer %d"), LastHit.Tile.Layer))];
	}
}

void SNavigationViewportOverlay::FillAreaTab(const FNavigationCursorMesh& Mesh, const FHistoricalItemMetadata& Metadata,
	const FNavigationTilePolygons* Polygons, int32 PolygonIndex)
{
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(bLinkCard ? ECardTab::Link : ECardTab::Polygon)];
	const FAreaDescription Description = DescribeArea(Mesh, Metadata.Area);
	(bLinkCard ? GetEngineDetailsPanel(ECardTab::Link) : Panel).AddSlot().AutoHeight()
	[MakeKeyValue(LOCTEXT("Area", "Area"), Description.Name
		+ (Description.Cost.IsEmpty() ? FString() : TEXT(": Travel cost ") + Description.Cost))];
	if (Metadata.bInCorridor)
	{
		GetEngineDetailsPanel(bLinkCard ? ECardTab::Link : ECardTab::Polygon).AddSlot().AutoHeight()
		[MakeKeyValue(LOCTEXT("PolygonFlags", "Polygon flags"), Metadata.Flags.IsSet() ?
			FString::Printf(TEXT("0x%04X"), static_cast<uint32>(Metadata.Flags.GetValue())) :
			LOCTEXT("PolygonFlagsNotRecorded", "Not recorded").ToString())];
	}
	else if (Polygons)
	{
		GetEngineDetailsPanel(bLinkCard ? ECardTab::Link : ECardTab::Polygon).AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("AreaFlags", "Flags"),
			Description.Flags.IsEmpty() ? FString(TEXT("None")) : Description.Flags)];
	}

	if (!Description.Description.IsEmpty() && (bLinkCard || Description.Description != TEXT("Default navigation area.")))
	{
		(bLinkCard ? GetEngineDetailsPanel(ECardTab::Link) : Panel).AddSlot().AutoHeight().Padding(0.f, 4.f)
		[
			SNew(STextBlock).Text(FText::FromString(Description.Description)).ColorAndOpacity(DimTextColor)
			.WrapTextAt(GetCardWrapWidth(40.f))
		];
	}

	if (Polygons)
	{
		double Size = 0.;
		double MinZ = DBL_MAX;
		double MaxZ = -DBL_MAX;
		TArray<int32> Triangles;
		for (int32 Triangle = 0; Triangle < Polygons->TrianglePolygons.Num(); ++Triangle)
		{
			if (Polygons->TrianglePolygons[Triangle] != PolygonIndex || !Polygons->TriangleIndices.IsValidIndex(Triangle * 3 + 2))
			{
				continue;
			}
			Triangles.Add(Triangle);
			const FVector& A = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3]];
			const FVector& B = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3 + 1]];
			const FVector& C = Polygons->Vertices[Polygons->TriangleIndices[Triangle * 3 + 2]];
			Size += FVector::CrossProduct(B - A, C - A).Size() * 0.5;
			MinZ = FMath::Min3(MinZ, A.Z, FMath::Min(B.Z, C.Z));
			MaxZ = FMath::Max3(MaxZ, A.Z, FMath::Max(B.Z, C.Z));
		}
		if (!Triangles.IsEmpty())
		{
			Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("PolygonSize", "Size"),
				FString::Printf(TEXT("%.1f m2, height %.0f to %.0f cm"), Size / 10000., MinZ, MaxZ))];
		}

		if (Polygons->Centers.IsValidIndex(PolygonIndex))
		{
			const FVector Center = Polygons->Centers[PolygonIndex];
			const FString Position = FString::Printf(TEXT("%.0f, %.0f, %.0f"), Center.X, Center.Y, Center.Z);
			Panel.AddSlot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[MakeKeyValue(LOCTEXT("Position", "Position"), Position + TEXT(" cm"))]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					MakeButton(LOCTEXT("Copy", "Copy"), [Position]()
					{
						FPlatformApplicationMisc::ClipboardCopy(*Position);
					})
				]
			];
		}
	}
}

void SNavigationViewportOverlay::FillTileTab(const FNavigationCursorTile& Tile, bool bInWindow)
{
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(ECardTab::Tile)];
	const FNavigationTilePolygons* const Polygons = bInWindow && Tile.HasCurrentPolygons() ? Tile.Polygons.Get() : nullptr;
	if (Polygons)
	{
		GetEngineDetailsPanel(ECardTab::Tile).AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SBox).WidthOverride(118.f)[SNew(STextBlock).Text(LOCTEXT("TilePolygons", "Polygons")).ColorAndOpacity(DimTextColor)]]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(STextBlock).WrapTextAt(GetCardWrapWidth(170.f)).Text_Lambda([this, Areas = Polygons->Areas.Num(), Links = Polygons->Links.Num(),
					Bytes = Polygons->PayloadBytes, PolygonTime = Tile.PolygonTime]()
				{
					return FText::FromString(FString::Printf(TEXT("%d polygons, %d links, %.1f KB, captured %s"),
						Areas, Links, Bytes / 1024., *FormatCardAge(CardTime, PolygonTime)));
				})
			]
		];
	}
	else
	{
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("TilePolygons", "Polygons"), bInWindow ?
			TEXT("Not recorded: polygon recording is off or the capture is pending") :
			TEXT("Not recorded: outside every player's polygon area"))];
	}

	if (Tile.Rebuilds > 0)
	{
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("Rebuilds", "Rebuilds"),
			FString::Printf(TEXT("%d in the shown history, last in %.2f ms"), Tile.Rebuilds, Tile.BuildMilliseconds))];
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("BuildTime", "Build time"),
			FString::Printf(TEXT("avg %.2f ms, max %.2f ms"), Tile.TotalBuildMilliseconds / Tile.Rebuilds, Tile.MaxBuildMilliseconds))];
		TSharedRef<SHorizontalBox> Sparkline = SNew(SHorizontalBox);
		for (const double Milliseconds : Tile.RecentBuildMilliseconds)
		{
			const float Height = FMath::Max(2.f, static_cast<float>(28. * Milliseconds / FMath::Max(Tile.MaxBuildMilliseconds, 1.e-3)));
			Sparkline->AddSlot().AutoWidth().VAlign(VAlign_Bottom).Padding(1.f, 0.f)
			[
				SNew(SBox).WidthOverride(9.f).HeightOverride(Height).ToolTipText(FText::FromString(FString::Printf(TEXT("%.2f ms"), Milliseconds)))
				[
					SNew(SImage).Image(FAppStyle::GetBrush("WhiteBrush")).ColorAndOpacity(FLinearColor(0.23f, 0.51f, 0.84f))
				]
			];
		}
		GetEngineDetailsPanel(ECardTab::Tile).AddSlot().AutoHeight().Padding(118.f, 2.f, 0.f, 4.f)[SNew(SBox).HeightOverride(28.f).HAlign(HAlign_Left)[Sparkline]];
	}
	else
	{
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("Rebuilds", "Rebuilds"), TEXT("None measured in the shown history"))];

	}

	if (Tile.LastWait >= 0.)
	{
		Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("LastWait", "Last wait"),
			FString::Printf(TEXT("dirty to rebuilt in %.2f s"), Tile.LastWait))];
	}

}

void SNavigationViewportOverlay::FillLinkTab(const FNavigationRecordedLink& Link)
{
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(ECardTab::Link)];
	const FVector Gap = Link.End - Link.Start;
	Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("Gap", "Gap"), FString::Printf(TEXT("%.2f m across, %.2f m %s"),
		Gap.Size2D() / 100., FMath::Abs(Gap.Z) / 100., Gap.Z < 0. ? TEXT("down") : TEXT("up")))];
	Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("Start", "Start"),
		FString::Printf(TEXT("%.0f, %.0f, %.0f cm"), Link.Start.X, Link.Start.Y, Link.Start.Z))];
	Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("End", "End"),
		FString::Printf(TEXT("%.0f, %.0f, %.0f cm"), Link.End.X, Link.End.Y, Link.End.Z))];
	const FString Owner = Link.bGenerated ? FString(TEXT("Navigation link generation")) : Link.OwnerPath.IsEmpty() ?
		FString(TEXT("Unknown")) : FNavigationObjectResolver::GetDisplayName(Link.OwnerPath, FString());
	Panel.AddSlot().AutoHeight()[MakeKeyValue(LOCTEXT("MadeBy", "Made by"), Owner)];
}

void SNavigationViewportOverlay::FocusConnection(const FNavigationHoverHit& Hit, const FBox& Bounds)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger)
	{
		return;
	}
	const double Time = bPathfindingGeometryCard ? CardTime : Debugger->GetScrubTime();
	FNavigationCursorState State;
	Model->StateModel.ReadAt(Time, 1., State);
	SelectHitAt(Hit, State);
	RowHover = FNavigationHoverHit();
	PublishHighlight();
	if (FNavigationObjectResolver::CanFocusCamera())
	{
		const FNavigationRecordedMesh* const Mesh = Model->FindMesh(RewindDebugger::FObjectId(Hit.NavDataId));
		FNavigationObjectResolver::Focus(TOptional<double>(Time), Bounds, Mesh ? Mesh->WorldId : 0);
	}
}

void SNavigationViewportOverlay::FillConnectionsTab(
	const FNavigationCursorMesh& Mesh, const TArray<FNavigationConnection>& Connections)
{
	using namespace UE::Navigation::Rewind;
	using EKind = ENavigationPathfindingTargetKind;
	int32 ShownConnections = 0;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(ECardTab::Connections)];
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(View.SelectedQuery);
	const bool bPathItems = Query && (View.bQueryDetails || View.ResolveNavmesh(*Query) == LastHit.NavDataId);
	const auto GetKind = [](const FNavigationConnection& Connection)
	{
		return Connection.PathfindingTarget.Query.QueryId ? Connection.PathfindingTarget.Kind :
			Connection.LinkIndex != INDEX_NONE ? EKind::Link : EKind::Polygon;
	};
	const EKind PathGroups[] = {EKind::Point, EKind::Segment, EKind::Polygon, EKind::Link,
		EKind::RequestedStart, EKind::StartExtent, EKind::DestinationGap};
	const auto GetGroup = [GetKind](const FNavigationConnection& Connection)
	{
		const EKind Kind = GetKind(Connection);
		return Kind == EKind::RequestedEnd || Kind == EKind::ProjectedStart || Kind == EKind::ProjectedEnd ?
			EKind::RequestedStart : Kind == EKind::EndExtent ? EKind::StartExtent : Kind;
	};
	for (int32 Section = 0; Section < (bPathItems ? UE_ARRAY_COUNT(PathGroups) : bLinkCard ? 1 : 2); ++Section)
	{
		const EKind Kind = bPathItems ? PathGroups[Section] : !bLinkCard && Section == 0 ? EKind::Link : EKind::Polygon;
		const bool bLinks = Kind == EKind::Link;
		int32 Count = 0;
		for (const FNavigationConnection& Connection : Connections)
		{
			Count += GetGroup(Connection) == Kind ? 1 : 0;
		}

		if (bPathItems && (Count == 0 ||
			(View.SelectedItem.Kind == EKind::Segment && Kind == EKind::Polygon) ||
			(View.SelectedItem.Kind == EKind::Query && (Kind == EKind::Point || Kind == EKind::Polygon))))
		{
			continue;
		}

		const FText Heading = Kind == EKind::RequestedStart ? LOCTEXT("ConnectionEndpoints", "Endpoints ({0})") :
			Kind == EKind::StartExtent ? LOCTEXT("ConnectionExtents", "Search extents ({0})") :
			Kind == EKind::DestinationGap ? LOCTEXT("ConnectionGaps", "Gaps ({0})") : Kind == EKind::Point ? LOCTEXT("ConnectionPoints", "Points ({0})") :
			Kind == EKind::Segment ? LOCTEXT("ConnectionSegments", "Segments ({0})") :
			bLinks ? LOCTEXT("ConnectionLinks", "Links ({0})") : bPathItems ?
			LOCTEXT("ConnectionPolygons", "Polygons ({0})") : bLinkCard ?
			LOCTEXT("ConnectionEnds", "End polygons ({0})") : LOCTEXT("ConnectionNeighbors", "Neighbor polygons ({0})");
		Panel.AddSlot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)
		[SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
		.Text(FText::Format(Heading, Count))];
		if (Count == 0)
		{
			Panel.AddSlot().AutoHeight()[SNew(STextBlock).Text(LOCTEXT("NoConnections", "None recorded"))
			.ColorAndOpacity(DimTextColor)];
		}
		for (const FNavigationConnection& Connection : Connections)
		{
			if (GetGroup(Connection) != Kind)
			{
				continue;
			}
			const FNavigationCursorTile* const Tile = Mesh.Tiles.Find(Connection.Tile);
			const FNavigationTilePolygons* const Polygons = Tile && Tile->HasCurrentPolygons()
				&& Mesh.IsTileGeometryVisible(Connection.Tile) ? Tile->Polygons.Get() : nullptr;
			FString Text;
			FString Detail;
			FText PathLabel;
			FText PathDetail;
			FBox Bounds(ForceInit);
			const FNavigationPathfindingTarget Target = Connection.PathfindingTarget;
			const bool bPathTarget = Query && Target.Query == View.SelectedQuery;
			const UE::Navigation::FPathfindingRecord* const MetadataQuery =
				bPathTarget || bPathfindingGeometryCard ? Query.Get() : nullptr;
			const bool bRecorded = bPathTarget || (Polygons &&
				(Polygons->Links.IsValidIndex(Connection.LinkIndex) || Polygons->Areas.IsValidIndex(Connection.PolygonIndex)));
			if (bPathTarget && (Kind == EKind::Point || Kind == EKind::Segment))
			{
				PathLabel = GetPathfindingItemTitle(Target, Query->GetPointCount());
				FVector PointLocation;
				if (UE::Navigation::ReadPathfindingPointLocation(*Query, Target.Index, PointLocation))
				{
					Bounds += PointLocation;
					FVector NextLocation;
					if (Kind == EKind::Segment && UE::Navigation::ReadPathfindingPointLocation(*Query, Target.Index + 1, NextLocation))
					{
						Bounds += NextLocation;
					}

					PathDetail = Kind == EKind::Segment ? FText::GetEmpty() :
						GetPathfindingPositionText(PointLocation);
				}
			}
			else if (bPathTarget && (Kind == EKind::RequestedStart || Kind == EKind::StartExtent || Kind == EKind::DestinationGap))
			{
				PathLabel = GetPathfindingItemTitle(Target, Query->GetPointCount());
				Bounds = View.GetItemBounds(Target);
			}
			else if (bLinks && Polygons && Polygons->Links.IsValidIndex(Connection.LinkIndex))
			{
				const FNavigationRecordedLink& Link = Polygons->Links[Connection.LinkIndex];
				const FVector Gap = Link.End - Link.Start;
				Text = FString::Printf(TEXT("%s: %.2f m across, %.2f m %s"), Link.bBidirectional ? TEXT("Both ways") :
					Connection.bIncoming ? TEXT("In, one way") : TEXT("Out, one way"),
					Gap.Size2D() / 100., FMath::Abs(Gap.Z) / 100., Gap.Z < 0. ? TEXT("down") : TEXT("up"));
				const TOptional<FNavigationConnection> Other = Mesh.FindPolygonAt(Connection.bIncoming ? Link.Start : Link.End);
				if (Other.IsSet())
				{
					const FNavigationTilePolygons& OtherPolygons = *Mesh.Tiles.FindChecked(Other->Tile).Polygons;
					const FHistoricalItemMetadata Metadata = ReadHistoricalItemMetadata(MetadataQuery, OtherPolygons, Other->PolygonIndex);
					Detail = FString::Printf(TEXT("%s tile (%d, %d), area %s"), Connection.bIncoming ? TEXT("from") : TEXT("to"),
						Other->Tile.X, Other->Tile.Y, *DescribeArea(Mesh, Metadata.Area).Name);
				}
				else
				{
					Detail = TEXT("Other end's polygon not recorded");
				}
				if (Link.bGenerated)
				{
					Detail += TEXT(", made by navigation link generation");
				}
				Bounds += Link.Start;
				Bounds += Link.End;
				Bounds = Bounds.ExpandBy(100.);
			}
			else if (Polygons && Polygons->Areas.IsValidIndex(Connection.PolygonIndex))
			{
				double Size = 0.;
				Bounds = Mesh.GetPolygonBounds(Connection.Tile, Connection.PolygonIndex, &Size);
				const FHistoricalItemMetadata Metadata = ReadHistoricalItemMetadata(MetadataQuery, *Polygons, Connection.PolygonIndex);
				Text = FString::Printf(TEXT("Polygon in tile (%d, %d): area %s, %.1f m2"), Connection.Tile.X, Connection.Tile.Y,
					*DescribeArea(Mesh, Metadata.Area).Name, Size / 10000.);
				if (!bLinkCard && !bPathItems)
				{
					Detail = FString::Printf(TEXT("%sshares a %.1f m edge"), Connection.Tile == LastHit.Tile ? TEXT("") : TEXT("next tile, "),
						Connection.SharedEdgeLength / 100.);
				}
			}
			else if (bPathTarget)
			{
				PathLabel = bLinks ? LOCTEXT("ConnectedLink", "Nav link") :
					Connection.PolygonIndex != INDEX_NONE ?
						FText::Format(LOCTEXT("ConnectedPolygon", "Polygon in tile ({0}, {1})"), Connection.Tile.X, Connection.Tile.Y) :
						LOCTEXT("ConnectedPolygonUnknownTile", "Polygon (tile not recorded)");
				PathDetail = LOCTEXT("ConnectionMissingGeometry", "Historical tile snapshot not recorded");
			}
			else
			{
				Text = FString::Printf(TEXT("Tile (%d, %d): next tile not recorded"), Connection.Tile.X, Connection.Tile.Y);
			}
			const FNavigationHoverHit Hit{bPathTarget ? View.ResolveNavmesh(*Query) : LastHit.NavDataId,
				Connection.Tile, Connection.PolygonIndex, Connection.LinkIndex};
			const auto Select = [this, Target, Hit, Bounds, bPathTarget, bRecorded]()
			{
				if (!bRecorded)
				{
					return;
				}

				if (bPathTarget)
				{
					Model->GetPathfindingViewModel().InspectItem(Target);
					UpdatePathfindInspector();
				}
				else
				{
					FocusConnection(Hit, Bounds);
				}
			};
			TSharedRef<SWidget> ConnectionContent =
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(PathLabel.IsEmpty() ? FText::FromString(Text) : PathLabel)
					.WrapTextAt(GetCardWrapWidth(130.f))]
					+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(PathDetail.IsEmpty() ? FText::FromString(Detail) : PathDetail)
					.ColorAndOpacity(DimTextColor).WrapTextAt(GetCardWrapWidth(130.f))]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
				[MakeButton(LOCTEXT("FocusConnection", "Focus"), Select, bRecorded)];
			if (bPathTarget)
			{
				ConnectionContent = MakePathfindingDetailRow(
					PathLabel.IsEmpty() ? FText::FromString(Text) : PathLabel,
					PathDetail.IsEmpty() ? FText::FromString(Detail) : PathDetail,
					FText::GetEmpty(), TAttribute<float>::CreateLambda([this]()
					{
						return FMath::Max(60.f, GetCardWidth(ViewportWidth) - 320.f);
					}), MakePathfindingItemActions(Model.ToSharedRef(), Target, Bounds));
			}

			Panel.AddSlot().AutoHeight().Padding(0.f, 3.f)
			[
				SNew(SConnectionRow)
				.OnSelect_Lambda(Select)
				.OnEnter_Lambda([this, Hit, bRecorded, Target, bPathTarget]()
				{
					RowHover = bRecorded ? Hit : FNavigationHoverHit();
					if (bPathTarget)
					{
						FNavigationPathfindingViewModel& Current = Model->GetPathfindingViewModel();
						Current.PreviewItem(Target, this);
					}
					PublishHighlight();
				})
				.OnLeave_Lambda([this, Target]()
				{
					RowHover = FNavigationHoverHit();
					FNavigationPathfindingViewModel& Current = Model->GetPathfindingViewModel();
					Current.ClearPreview(Target, this);
					PublishHighlight();
				})
				[
					ConnectionContent
				]
			];
			++ShownConnections;
		}
	}
	TabLabels[static_cast<int32>(ECardTab::Connections)] =
		FText::Format(LOCTEXT("ConnectionsTab", "Connections ({0})"), ShownConnections);
}

void SNavigationViewportOverlay::FillDirtyTab()
{
	const FNavigationRecordedMesh* const RecordedMesh = Model->FindMesh(RewindDebugger::FObjectId(LastHit.NavDataId));
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(ECardTab::Dirty)];
	if (CardSources.IsEmpty())
	{
		Panel.AddSlot().AutoHeight()
		[
			SNew(STextBlock).Text(LOCTEXT("NoDirty", "No dirty request marked this tile in the shown history.")).ColorAndOpacity(DimTextColor)
		];
		return;
	}

	TArray<TSharedRef<SWidget>> Rows;
	for (const TSharedRef<FNavigationDirtySourceSummary>& Source : CardSources)
	{
		Rows.Add(SNew(SHorizontalBox).ToolTipText_Lambda([Source]()
			{
				return FText::FromString(FNavigationObjectResolver::GetDisplayName(Source->SourcePath, Source->Source)
					+ TEXT("\n") + DescribeDirtySource(*Source));
			})
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text(FText::FromString(FNavigationObjectResolver::GetDisplayName(Source->SourcePath, Source->Source)))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
				[
					SNew(STextBlock).ColorAndOpacity_Lambda([Source]()
					{
						const bool bRebuilt = Source->Totals.LastWaitingTiles == 0
							|| (Source->Totals.LastWaitingTiles == INDEX_NONE && Source->Totals.LastCompletedTime >= Source->Totals.LastTime);
						return FSlateColor(bRebuilt ? FLinearColor(0.55f, 0.89f, 0.62f) : FLinearColor(1.f, 0.84f, 0.42f));
					}).Text_Lambda([Source]()
					{
						const bool bRebuilt = Source->Totals.LastWaitingTiles == 0
							|| (Source->Totals.LastWaitingTiles == INDEX_NONE && Source->Totals.LastCompletedTime >= Source->Totals.LastTime);
						return bRebuilt ? LOCTEXT("SourceRebuilt", "rebuilt") :
							Source->Totals.LastWaitingTiles == INDEX_NONE ? LOCTEXT("SourceProgressUnavailable", "unavailable") :
							LOCTEXT("SourceWaiting", "waiting");
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
			[
				SNew(SBox).WidthOverride(34.f)
				[
					SNew(STextBlock).Text_Lambda([Source]()
					{
						return FText::AsNumber(Source->Totals.Requests);
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
			[
				SNew(SBox).WidthOverride(64.f)
				[
					SNew(STextBlock).Text_Lambda([this, Source]()
					{
						return FText::FromString(FormatCardAge(CardTime, Source->Totals.LastTime));
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(DirtyActionsWidth)
				[FNavigationObjectResolver::MakeSourceActions([Source, WorldId = RecordedMesh ? RecordedMesh->WorldId : 0]()
				{
					FNavigationFocusTarget Target;
					Target.Time = Source->Totals.LastTime;
					Target.Bounds = Source->Totals.LastBounds;
					Target.WorldId = WorldId;
					return Target;
				}, Source->SourcePath, Source->bSpawnedAtRuntime)]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
			[
				SNew(SComboButton).ButtonContent()[SNew(STextBlock).Text(LOCTEXT("DirtyPathfinds", "Pathfinds"))]
				.OnGetMenuContent_Lambda([this, Source]()
				{
					return MakeDirtyPathfindingMenu(Model.ToSharedRef(), Source->Source,
						LastHit.NavDataId, LastHit.Tile, CardTime, CardTime - GetDefault<UNavigationRewindSettings>()->HistoryShownSeconds);
				})
			]);
	}

	Panel.AddSlot().AutoHeight()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(STextBlock).ColorAndOpacity(DimTextColor).Text_Lambda([this]()
			{
				int32 Requests = 0;
				for (const TSharedRef<FNavigationDirtySourceSummary>& Source : CardSources)
				{
					Requests += Source->Totals.Requests;
				}
				return FText::Format(LOCTEXT("DirtyHeader", "Source ({0})"), Requests);
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
		[
			SNew(SBox).WidthOverride(34.f)[SNew(STextBlock).Text(LOCTEXT("Times", "Times")).ColorAndOpacity(DimTextColor)]
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
		[
			SNew(SBox).WidthOverride(64.f)[SNew(STextBlock).Text(LOCTEXT("Last", "Last")).ColorAndOpacity(DimTextColor)]
		]
		+ SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(DirtyActionsWidth)]
	];
	Panel.AddSlot().AutoHeight()[MakeCardList(Rows)];
}

void SNavigationViewportOverlay::FillIssuesTab(const TArray<const FNavigationActiveIssue*>& Issues)
{
	using namespace UE::Navigation::Rewind;
	SVerticalBox& Panel = *TabPanels[static_cast<int32>(ECardTab::Issues)];
	if (Issues.IsEmpty())
	{
		Panel.AddSlot().AutoHeight()
		[
			SNew(STextBlock).Text(LOCTEXT("NoTileIssues", "No active issue touches this tile.")).ColorAndOpacity(DimTextColor)
		];
		return;
	}

	TArray<TSharedRef<SWidget>> Rows;
	for (int32 Index = 0; Index < Issues.Num(); ++Index)
	{
		const FNavigationActiveIssue* const Issue = Issues[Index];
		const FString SourceLabel = FNavigationObjectResolver::GetDisplayName(Issue->SourcePath, Issue->Source);
		FString Message = Issue->Message;
		FString Fix = Issue->Fix;
		if (!Issue->Source.IsEmpty())
		{
			Message.ReplaceInline(*Issue->Source, *SourceLabel, ESearchCase::CaseSensitive);
			Fix.ReplaceInline(*Issue->Source, *SourceLabel, ESearchCase::CaseSensitive);
		}
		TSharedRef<SVerticalBox> Row = SNew(SVerticalBox);
		Row->AddSlot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(
				(Issue->Rule == TEXT("PersistentSource") || Issue->Rule == TEXT("GrowingQueue") || Issue->Rule == TEXT("SlowTile")) ? FLinearColor(1.f, 0.6f, 0.2f) : FLinearColor::White)
			.Text(FText::FromString(
				FNavigationStateModel::GetIssueTitle(Issue->Rule) + TEXT(": ") + Message))
		];
		if (!Fix.IsEmpty())
		{
			Row->AddSlot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(DimTextColor).Text(FText::FromString(TEXT("Fix: ") + Fix))
			];
		}
		Row->AddSlot().AutoHeight().HAlign(HAlign_Right)
		[
			FNavigationObjectResolver::MakeSourceActions([this, Index]()
			{
				return CardIssueTargets.IsValidIndex(Index) ? CardIssueTargets[Index] : FNavigationFocusTarget();
			}, Issue->SourcePath, Issue->bSpawnedAtRuntime, !Issue->SourcePath.IsEmpty())
		];
		Rows.Add(SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder")).Padding(4.f)[Row]);
	}
	Panel.AddSlot().AutoHeight()[MakeCardList(Rows)];
}

#undef LOCTEXT_NAMESPACE

