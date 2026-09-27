// Copyright Epic Games, Inc. All Rights Reserved.

#include "SlateInspectorToolset.h"

#include "SlateInspectorToolsetInputScope.h"
#include "SlateInspectorToolsetObserverManager.h"
#include "SlateInspectorToolsetRefCache.h"
#include "SlateInspectorToolsetSnapshotRenderer.h"
#include "SlateInspectorToolsetUMGResolver.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "Layout/Clipping.h"
#include "Layout/WidgetPath.h"
#include "Logging/StructuredLog.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogSlateInspectorToolset, Log, All);

static bool bEnableSlateInspectorToolset = true;

static void OnEnableSlateInspectorToolsetChanged(IConsoleVariable* Variable)
{
	if (GEditor == nullptr)
	{
		return;
	}

	if (USlateInspectorToolset* Toolset = GEditor->GetEditorSubsystem<USlateInspectorToolset>())
	{
		Toolset->SetToolsetEnabled(Variable->GetBool());
	}
}

static FAutoConsoleVariableRef CVarEnableSlateInspectorToolset(
	TEXT("SlateInspectorToolset.Enable"),
	bEnableSlateInspectorToolset,
	TEXT("Enable or disable SlateInspectorToolset registration. When disabled, its tools will not appear in the MCP tool list."),
	FConsoleVariableDelegate::CreateStatic(&OnEnableSlateInspectorToolsetChanged),
	ECVF_Default);

void USlateInspectorToolset::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UToolsetRegistrySubsystem>();
	SetToolsetEnabled(bEnableSlateInspectorToolset);

	if (FSlateApplication::IsInitialized())
	{
		PostTickDelegateHandle = FSlateApplication::Get().OnPostTick().AddUObject(this, &USlateInspectorToolset::OnSlatePostTick);
	}

	// Create a shallow default root observer (depth 0: window names only).
	// Use Observe() on specific windows or panels to drill deeper.
	RootObserverIdentifier = FSlateInspectorToolsetObserverManager::Get().AddObserver(nullptr, 0);

	EndPIEDelegateHandle = UE::Editor::PIE::OnEnd.AddUObject(this, &USlateInspectorToolset::OnEndPIE);
}

void USlateInspectorToolset::Deinitialize()
{
	UE::Editor::PIE::OnEnd.Remove(EndPIEDelegateHandle);
	EndPIEDelegateHandle.Reset();

	if (!RootObserverIdentifier.IsEmpty())
	{
		FSlateInspectorToolsetObserverManager::Get().RemoveObserver(RootObserverIdentifier);
		RootObserverIdentifier.Empty();
	}

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPostTick().Remove(PostTickDelegateHandle);
	}

	SetToolsetEnabled(false);
	Super::Deinitialize();
}

void USlateInspectorToolset::OnSlatePostTick(float DeltaTime)
{
	FSlateInspectorToolsetObserverManager::Get().Tick(DeltaTime);
}

void USlateInspectorToolset::OnEndPIE(bool bIsSimulating)
{
	// PIE teardown destroys game UMG widgets; purge their now-expired refs so a
	// subsequent ResolveRef fails immediately instead of after the next periodic purge.
	FSlateInspectorToolsetRefCache::Get().PurgeExpired();
}

void USlateInspectorToolset::SetToolsetEnabled(bool bEnabled)
{
	// RegisterToolsetClass returns void and can bail without registering, so assuming success
	// here would latch the flag on and stop the guard below ever retrying.
	if (bEnabled && !bToolsetRegistered)
	{
		UToolsetRegistry::RegisterToolsetClass(USlateInspectorToolset::StaticClass());
		bToolsetRegistered = UToolsetRegistry::IsToolsetClassRegistered(
			USlateInspectorToolset::StaticClass());
	}
	else if (!bEnabled && bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(USlateInspectorToolset::StaticClass());
		bToolsetRegistered = UToolsetRegistry::IsToolsetClassRegistered(
			USlateInspectorToolset::StaticClass());
	}
}

namespace UE::SlateInspectorToolset::Private
{

/** Escape a string for safe embedding in a JSON string value (RFC 8259). */
FString EscapeJsonString(const FString& Input)
{
	FString Result;
	Result.Reserve(Input.Len() + 16);
	for (TCHAR Character : Input)
	{
		switch (Character)
		{
		case TEXT('"'):  Result += TEXT("\\\""); break;
		case TEXT('\\'): Result += TEXT("\\\\"); break;
		case TEXT('\b'): Result += TEXT("\\b");  break;
		case TEXT('\f'): Result += TEXT("\\f");  break;
		case TEXT('\n'): Result += TEXT("\\n");  break;
		case TEXT('\r'): Result += TEXT("\\r");  break;
		case TEXT('\t'): Result += TEXT("\\t");  break;
		default:
			// Escape remaining ASCII control characters (U+0000..U+001F) per RFC 8259.
			if (Character < 0x20)
			{
				Result += FString::Printf(TEXT("\\u%04x"), static_cast<uint32>(Character));
			}
			else
			{
				Result += Character;
			}
			break;
		}
	}
	return Result;
}

/** Short human-readable identification of a widget for log messages. Text block text is truncated. */
FString DescribeWidget(TSharedRef<SWidget> Widget)
{
	static const FName TextBlockType(TEXT("STextBlock"));
	constexpr int32 MaxDescribedTextLength = 64;

	const FName WidgetType = Widget->GetType();
	FString Description = WidgetType.ToString();
	if (WidgetType == TextBlockType)
	{
		FString Text = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
		if (Text.Len() > MaxDescribedTextLength)
		{
			Text.LeftInline(MaxDescribedTextLength);
			Text += TEXT("...");
		}
		Description += FString::Printf(TEXT(" \"%s\""), *Text);
	}
	return Description;
}

/**
 * True when Widget has a non-zero arranged size, so there is a point inside it to aim at.
 *
 * @param OutReason  Filled in with why the widget cannot be aimed at.
 */
bool HasArrangedSize(TSharedRef<SWidget> Widget, FString& OutReason)
{
	const FVector2f LocalSize = Widget->GetTickSpaceGeometry().GetLocalSize();
	if (LocalSize.X <= 0.f || LocalSize.Y <= 0.f)
	{
		OutReason = FString::Printf(
			TEXT("%s has no arranged size (%gx%g) -- it is collapsed, or its window has not painted, so there is no point to aim at"),
			*DescribeWidget(Widget), LocalSize.X, LocalSize.Y);
		return false;
	}
	return true;
}

/**
 * True when a pointer event at Point would be routed to Widget or its branch. Assumes Widget has
 * an arranged size; see HasArrangedSize.
 *
 * Uses the same hit test as Slate's pointer routing (LocateWindowUnderMouse over the interactive
 * top-level windows). A hit on the widget or any descendant counts. A hit on an ancestor counts
 * only when the widget itself is not hit-test visible, since Slate then routes to the ancestor,
 * and nothing between them clips the point away.
 *
 * @param Windows    Interactive top-level windows, from FSlateApplication::GetInteractiveTopLevelWindows.
 * @param OutReason  When not null, filled in with what is in the way.
 */
bool PointReachesWidget(TSharedRef<SWidget> Widget, const FVector2D& Point, const TArray<TSharedRef<SWindow>>& Windows, FString* OutReason)
{
	FSlateApplication& SlateApp = FSlateApplication::Get();
	const FWidgetPath PathUnderPoint = SlateApp.LocateWindowUnderMouse(
		Point, Windows, /* bIgnoreEnabledStatus */ false, SlateApp.GetUserIndexForMouse());

	if (!PathUnderPoint.IsValid())
	{
		if (OutReason)
		{
			*OutReason = FString::Printf(
				TEXT("nothing is under (%g, %g) -- the widget's window is offscreen, hidden or minimized"),
				Point.X, Point.Y);
		}
		return false;
	}

	// The target is on the path: it either receives the event itself, or a descendant of it does
	// because the point is deeper inside. Both are hits on the target's own branch.
	if (PathUnderPoint.ContainsWidget(&Widget.Get()))
	{
		return true;
	}

	// Slate truncates the hit path at the first disabled widget, so a disabled target or ancestor
	// shows up as a hit on the nearest enabled ancestor. Walk up to that ancestor to tell the cases apart.
	// A target that is not hit-test visible is never on the path, so its own enabled state does not matter.
	const TSharedRef<SWidget> HitWidget = PathUnderPoint.GetLastWidget();
	const bool bTargetIsHitTestVisible = Widget->GetVisibility().IsHitTestVisible();
	TSharedPtr<SWidget> DisabledWidget;
	bool bPointIsOutsideAnIntermediate = false;
	bool bHitIsAncestorOfTarget = false;
	for (TSharedPtr<SWidget> Walk = Widget; Walk.IsValid(); Walk = Walk->GetParentWidget())
	{
		if (Walk == HitWidget)
		{
			bHitIsAncestorOfTarget = true;
			break;
		}
		const bool bCountsForEnabled = Walk != Widget || bTargetIsHitTestVisible;
		if (bCountsForEnabled && !DisabledWidget.IsValid() && !Walk->IsEnabled())
		{
			DisabledWidget = Walk;
		}

		// A widget between the target and the hit that clips, or that would itself have been hit,
		// hides the target wherever the point is outside it (e.g. a scroll panel with the target
		// scrolled out of view).
		const bool bCanHideTarget = Walk->GetVisibility().IsHitTestVisible() || Walk->GetClipping() != EWidgetClipping::Inherit;
		if (Walk != Widget && bCanHideTarget && !Walk->GetTickSpaceGeometry().IsUnderLocation(Point))
		{
			bPointIsOutsideAnIntermediate = true;
		}
	}

	if (bHitIsAncestorOfTarget && DisabledWidget.IsValid())
	{
		if (OutReason)
		{
			*OutReason = DisabledWidget == Widget
				? FString::Printf(
					TEXT("%s at (%g, %g) is disabled, so it cannot receive input"),
					*DescribeWidget(Widget), Point.X, Point.Y)
				: FString::Printf(
					TEXT("(%g, %g) is inside %s, but its ancestor %s in window '%s' is disabled, ")
					TEXT("so nothing inside it can receive input"),
					Point.X, Point.Y, *DescribeWidget(Widget), *DescribeWidget(DisabledWidget.ToSharedRef()),
					*PathUnderPoint.GetDeepestWindow()->GetTitle().ToString());
		}
		return false;
	}

	// An ancestor hit counts only when the target cannot take pointer input itself, so Slate routes
	// the event to the ancestor. Otherwise the target is clipped, culled or scrolled out of view.
	if (bHitIsAncestorOfTarget && !bTargetIsHitTestVisible && !bPointIsOutsideAnIntermediate)
	{
		return true;
	}

	if (OutReason)
	{
		*OutReason = bHitIsAncestorOfTarget
			? FString::Printf(
				TEXT("(%g, %g) is inside %s, but the point resolves to its ancestor %s in window '%s' ")
				TEXT("-- the widget is not under that point, so it is clipped, culled or scrolled out of view"),
				Point.X, Point.Y, *DescribeWidget(Widget), *DescribeWidget(HitWidget),
				*PathUnderPoint.GetDeepestWindow()->GetTitle().ToString())
			: FString::Printf(
				TEXT("(%g, %g) belongs to %s in window '%s', not to %s"),
				Point.X, Point.Y,
				*DescribeWidget(HitWidget),
				*PathUnderPoint.GetDeepestWindow()->GetTitle().ToString(),
				*DescribeWidget(Widget));
	}
	return false;
}

/** Convenience form of PointReachesWidget for a single point: also checks the arranged size. */
bool PointReachesWidget(TSharedRef<SWidget> Widget, const FVector2D& Point, FString& OutReason)
{
	return HasArrangedSize(Widget, OutReason)
		&& PointReachesWidget(Widget, Point, FSlateApplication::Get().GetInteractiveTopLevelWindows(), &OutReason);
}

/**
 * True when both coordinates of Point are in [0, 1].
 *
 * @param Name       Parameter name for the reason, e.g. "Position" or "StartPosition".
 * @param OutReason  Filled in with which value is out of range.
 */
bool IsNormalizedPoint(const FSlateInspectorToolsetNormalizedPoint& Point, const TCHAR* Name, FString& OutReason)
{
	if (Point.X < 0.f || Point.X > 1.f || Point.Y < 0.f || Point.Y > 1.f)
	{
		OutReason = FString::Printf(TEXT("%s (%g, %g) must be in [0, 1]: 0 = left/top edge, 0.5 = center, 1 = right/bottom edge"),
			Name, Point.X, Point.Y);
		return false;
	}
	return true;
}

/**
 * Screen point at a normalized position inside a widget; (0.5, 0.5) is the center.
 *
 * Slate's hit test includes both edges of a widget, so a point exactly on the edge can also belong
 * to the neighboring widget. Points are kept half a pixel inside the edges so 0 and 1 aim at the
 * widget's own outermost pixels.
 */
FVector2D WidgetScreenPointAt(TSharedRef<SWidget> Widget, double NormalizedX, double NormalizedY)
{
	const FGeometry& Geometry = Widget->GetTickSpaceGeometry();
	const FVector2D LocalSize(Geometry.GetLocalSize());

	auto InsetAxis = [](double Normalized, double Size)
	{
		constexpr double EdgeInset = 0.5;
		const double Local = FMath::Clamp(Normalized, 0.0, 1.0) * Size;
		return Size > 2.0 * EdgeInset ? FMath::Clamp(Local, EdgeInset, Size - EdgeInset) : Size * 0.5;
	};

	const FVector2D LocalPoint(InsetAxis(NormalizedX, LocalSize.X), InsetAxis(NormalizedY, LocalSize.Y));
	return FVector2D(Geometry.LocalToAbsolute(LocalPoint));
}

FVector2D WidgetScreenPointAt(TSharedRef<SWidget> Widget, const FSlateInspectorToolsetNormalizedPoint& Point)
{
	return WidgetScreenPointAt(Widget, Point.X, Point.Y);
}

/**
 * Pick the window a screenshot with no ref should capture: the active top-level window if it is
 * visible, otherwise the first visible regular window, otherwise the first visible window.
 */
TSharedPtr<SWindow> ResolveDefaultScreenshotWindow()
{
	FSlateApplication& SlateApp = FSlateApplication::Get();

	TSharedPtr<SWindow> ActiveWindow = SlateApp.GetActiveTopLevelWindow();
	if (ActiveWindow.IsValid() && ActiveWindow->IsVisible() && !ActiveWindow->IsWindowMinimized())
	{
		return ActiveWindow;
	}

	TArray<TSharedRef<SWindow>> VisibleWindows;
	SlateApp.GetAllVisibleWindowsOrdered(VisibleWindows);
	if (VisibleWindows.IsEmpty())
	{
		return nullptr;
	}

	for (const TSharedRef<SWindow>& Window : VisibleWindows)
	{
		if (Window->IsRegularWindow())
		{
			return Window;
		}
	}

	return VisibleWindows[0];
}

/**
 * The most recent refusal recorded by an action tool. Game-thread only. Seq increments on each
 * refusal, so a caller can compare it before and after an action.
 */
struct FRefusalRecord
{
	int32 Seq = 0;
	FString Tool;
	FString Target;
	FString Reason;
};
FRefusalRecord GLastRefusal;

} // namespace UE::SlateInspectorToolset::Private

// -- Helpers ----------------------------------------------------------

TSharedPtr<SWidget> USlateInspectorToolset::ResolveRefOrWarn(const FString& Ref)
{
	TSharedPtr<SWidget> Widget = FSlateInspectorToolsetRefCache::Get().ResolveRef(Ref);
	if (!Widget.IsValid())
	{
		UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: Could not resolve ref '{Ref}'", Ref);
	}
	return Widget;
}

TSharedPtr<SWidget> USlateInspectorToolset::ResolveRefOrRefuse(const FString& Tool, const FString& Ref)
{
	TSharedPtr<SWidget> Widget = FSlateInspectorToolsetRefCache::Get().ResolveRef(Ref);
	if (!Widget.IsValid())
	{
		RecordRefusal(Tool, Ref, FString::Printf(TEXT("could not resolve ref '%s'"), *Ref));
	}
	return Widget;
}

void USlateInspectorToolset::RecordRefusal(const FString& Tool, const FString& Target, const FString& Reason)
{
	UE::SlateInspectorToolset::Private::FRefusalRecord& Record = UE::SlateInspectorToolset::Private::GLastRefusal;
	++Record.Seq;
	Record.Tool = Tool;
	Record.Target = Target;
	Record.Reason = Reason;

	UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: {Tool} refused -- {Reason}", Tool, Reason);
}

FString USlateInspectorToolset::LastRefusal()
{
	const UE::SlateInspectorToolset::Private::FRefusalRecord& Record = UE::SlateInspectorToolset::Private::GLastRefusal;
	return FString::Printf(
		TEXT("{\"seq\":%d,\"tool\":\"%s\",\"target\":\"%s\",\"reason\":\"%s\"}"),
		Record.Seq,
		*UE::SlateInspectorToolset::Private::EscapeJsonString(Record.Tool),
		*UE::SlateInspectorToolset::Private::EscapeJsonString(Record.Target),
		*UE::SlateInspectorToolset::Private::EscapeJsonString(Record.Reason));
}

FKey USlateInspectorToolset::ParseMouseButtonKey(const FString& Button)
{
	if (Button.Equals(TEXT("right"), ESearchCase::IgnoreCase))
	{
		return EKeys::RightMouseButton;
	}
	if (Button.Equals(TEXT("middle"), ESearchCase::IgnoreCase))
	{
		return EKeys::MiddleMouseButton;
	}
	return EKeys::LeftMouseButton;
}

bool USlateInspectorToolset::SimulateClick(const FString& Tool, const FString& Target, TSharedRef<SWidget> Widget, FKey MouseButton, bool bDoubleClick,
	const FModifierKeysState& ModifierKeys, const FSlateInspectorToolsetNormalizedPoint& Position)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(Widget);
	if (!Window.IsValid())
	{
		RecordRefusal(Tool, Target, TEXT("the widget is not in any window, so there is nothing to send the event to"));
		return false;
	}

	// In PIE, release any foreign mouse capture (e.g. the game viewport) so the
	// synthetic events below hit-test to this widget, restoring it afterward.
	// No-op in the editor, where nothing holds capture between tool calls.
	FScopedSlateInputRedirect InputRedirect(Widget);

	const FVector2D ScreenPoint = UE::SlateInspectorToolset::Private::WidgetScreenPointAt(Widget, Position);
	UE::SlateInspectorToolset::Private::MovePlatformCursorForPointerInput(ScreenPoint);

	// Capture is released above before this test, so it reflects where the click will land.
	FString MissReason;
	if (!UE::SlateInspectorToolset::Private::PointReachesWidget(Widget, ScreenPoint, MissReason))
	{
		RecordRefusal(Tool, Target, MissReason);
		return false;
	}

	// Move Slate's pointer without moving the OS cursor, except on Mac.
	FScopedSlateDetachedCursor DetachedCursor;

	DetachedCursor.SetCursorPos(ScreenPoint);

	// Send a mouse move so Slate updates its hover tracking, widget path
	// cache, and window z-order for hit-testing.
	FPointerEvent MoveEvent(
		0,
		ScreenPoint,
		ScreenPoint,
		TSet<FKey>(),
		EKeys::Invalid,
		0.0f,
		ModifierKeys);
	FSlateApplication::Get().ProcessMouseMoveEvent(MoveEvent);

	TSet<FKey> PressedButtons;
	PressedButtons.Add(MouseButton);

	FPointerEvent MouseEvent(
		0,
		ScreenPoint,
		ScreenPoint,
		PressedButtons,
		MouseButton,
		0.0f,
		ModifierKeys);

	if (bDoubleClick)
	{
		FSlateApplication::Get().ProcessMouseButtonDoubleClickEvent(Window->GetNativeWindow(), MouseEvent);
	}
	else
	{
		FSlateApplication::Get().ProcessMouseButtonDownEvent(Window->GetNativeWindow(), MouseEvent);
	}

	// Release for both paths. ProcessMouseButtonDoubleClickEvent implies a
	// mouse-down, so we must release to avoid leaving widgets in pressed state.
	FPointerEvent MouseUpEvent(
		0,
		ScreenPoint,
		ScreenPoint,
		TSet<FKey>(),
		MouseButton,
		0.0f,
		ModifierKeys);
	FSlateApplication::Get().ProcessMouseButtonUpEvent(MouseUpEvent);

	return true;
}

// -- Snapshot tools ---------------------------------------------------

FString USlateInspectorToolset::Snapshot(const FString& Ref, int32 MaxDepth, bool bIncludeSourceLocations)
{
	MaxDepth = FMath::Max(MaxDepth, 0);

	TSharedPtr<SWidget> Root;
	if (!Ref.IsEmpty())
	{
		Root = ResolveRefOrWarn(Ref);
		if (!Root.IsValid())
		{
			return TEXT("Error: Could not resolve ref");
		}
	}

	// If an observer covers this root, return its cached snapshot.
	if (!bIncludeSourceLocations)
	{
		FString CachedSnapshot = FSlateInspectorToolsetObserverManager::Get().FindMatchingObserverSnapshot(Root, MaxDepth);
		if (!CachedSnapshot.IsEmpty())
		{
			return CachedSnapshot;
		}
	}

	// No observer covers this request. Render fresh without resetting the cache
	// (observers may be maintaining refs for other subtrees).
	return FSlateInspectorToolsetSnapshotRenderer::Render(Root, MaxDepth, bIncludeSourceLocations, /* bResetCache */ false);
}

FSlateInspectorToolsetUMGInfoResult USlateInspectorToolset::GetUMGInfo(const FString& Ref)
{
	FSlateInspectorToolsetUMGInfoResult Result;

	TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Ref);
	if (!Widget.IsValid())
	{
		Result.Error = TEXT("Could not resolve ref");
		return Result;
	}

	TOptional<FSlateInspectorToolsetUMGInfo> Info = FSlateInspectorToolsetUMGResolver::Resolve(Widget.ToSharedRef());
	if (!Info.IsSet())
	{
		Result.Error = TEXT("No UMG metadata found (pure Slate widget)");
		return Result;
	}

	// SourceObject is weak: the authoring UWidget can be collected while the SWidget
	// and its metadata outlive it (PIE teardown). Report that as an error so a null
	// Widget handle never reads as success, while still returning the metadata fields
	// the caller can use to identify what the widget was.
	Result.Widget = Info->SourceObject.Get();
	if (Result.Widget == nullptr)
	{
		Result.Error = TEXT("UMG metadata found but the authoring UWidget is no longer live");
	}

	Result.WidgetName = Info->WidgetName;
	Result.WidgetClass = Info->WidgetClassName;
	Result.Asset = Info->AssetPath;
	Result.ResolvedVia = Info->bResolvedOnParent ? TEXT("parent") : TEXT("self");

	for (const TPair<FString, FString>& Outer : Info->OuterUserWidgetChain)
	{
		FSlateInspectorToolsetUMGOuter& Entry = Result.OuterUserWidgets.AddDefaulted_GetRef();
		Entry.Name = Outer.Key;
		Entry.Class = Outer.Value;
	}

	return Result;
}

FString USlateInspectorToolset::Observe(const FString& Ref, int32 MaxDepth)
{
	MaxDepth = FMath::Max(MaxDepth, 0);

	TSharedPtr<SWidget> RootWidget;
	if (!Ref.IsEmpty())
	{
		RootWidget = ResolveRefOrWarn(Ref);
		if (!RootWidget.IsValid())
		{
			return TEXT("Error: Could not resolve ref");
		}
	}

	return FSlateInspectorToolsetObserverManager::Get().AddObserver(RootWidget, MaxDepth);
}

bool USlateInspectorToolset::Unobserve(const FString& Identifier)
{
	return FSlateInspectorToolsetObserverManager::Get().RemoveObserver(Identifier);
}

FString USlateInspectorToolset::ListObservers()
{
	TArray<FSlateInspectorToolsetObserver> Observers = FSlateInspectorToolsetObserverManager::Get().GetObservers();

	FString Result = TEXT("[");
	for (int32 Index = 0; Index < Observers.Num(); ++Index)
	{
		const FSlateInspectorToolsetObserver& Observer = Observers[Index];
		if (Index > 0)
		{
			Result += TEXT(", ");
		}

		FString RootRef;
		if (!Observer.bRoot)
		{
			TSharedPtr<SWidget> RootWidget = Observer.RootWidget.Pin();
			if (RootWidget.IsValid())
			{
				RootRef = FSlateInspectorToolsetRefCache::Get().FindRef(RootWidget.ToSharedRef());
			}
		}

		Result += FString::Printf(
			TEXT("{\"identifier\": \"%s\", \"root\": %s, \"rootRef\": \"%s\", \"maxDepth\": %d, \"cachedSnapshotSize\": %d}"),
			*UE::SlateInspectorToolset::Private::EscapeJsonString(Observer.Identifier),
			Observer.bRoot ? TEXT("true") : TEXT("false"),
			*UE::SlateInspectorToolset::Private::EscapeJsonString(RootRef),
			Observer.MaxDepth,
			Observer.CachedSnapshotText.Len());
	}
	Result += TEXT("]");

	return Result;
}

FToolsetImage USlateInspectorToolset::Screenshot(const FString& Ref)
{
	FToolsetImage Result;

	if (!FSlateApplication::IsInitialized())
	{
		UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: Screenshot requires Slate; none is running");
		return Result;
	}

	TSharedPtr<SWidget> Widget;
	if (!Ref.IsEmpty())
	{
		Widget = ResolveRefOrWarn(Ref);
	}
	else
	{
		Widget = UE::SlateInspectorToolset::Private::ResolveDefaultScreenshotWindow();
	}

	if (!Widget.IsValid())
	{
		UE_LOGFMT(LogSlateInspectorToolset, Warning,
			"SlateInspectorToolset: Screenshot found nothing to capture (ref '{Ref}'). Call Windows('list') and pass a window ref.", Ref);
		return Result;
	}

	// TakeScreenshot asserts on a widget that is not reachable from a live window, so check first.
	FWidgetPath WidgetPath;
	if (!FSlateApplication::Get().FindPathToWidget(Widget.ToSharedRef(), WidgetPath))
	{
		UE_LOGFMT(LogSlateInspectorToolset, Warning,
			"SlateInspectorToolset: Screenshot target {Widget} is no longer in any visible window (ref '{Ref}')",
			UE::SlateInspectorToolset::Private::DescribeWidget(Widget.ToSharedRef()), Ref);
		return Result;
	}

	constexpr bool bForceOpaque = true;
	TArray<FColor> ColorData;
	FIntVector Size = FIntVector::ZeroValue;
	if (!FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), ColorData, Size))
	{
		// TakeScreenshot also returns false for an empty capture, e.g. a widget arranged to zero size.
		UE_LOGFMT(LogSlateInspectorToolset, Warning,
			"SlateInspectorToolset: Slate declined to capture {Widget} in window '{Window}' ({Width}x{Height}, {Pixels} pixels)",
			UE::SlateInspectorToolset::Private::DescribeWidget(Widget.ToSharedRef()),
			WidgetPath.GetWindow()->GetTitle().ToString(), Size.X, Size.Y, ColorData.Num());
		return Result;
	}

	Result.SetFromImageView(FImageView(ColorData.GetData(), Size.X, Size.Y), bForceOpaque);

	return Result;
}

// -- Action tools -----------------------------------------------------

bool USlateInspectorToolset::Click(const FString& Ref, const FSlateInspectorToolsetClickParams& Params)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> Widget = ResolveRefOrRefuse(TEXT("click"), Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	FString InvalidReason;
	if (!UE::SlateInspectorToolset::Private::IsNormalizedPoint(Params.Position, TEXT("Position"), InvalidReason))
	{
		RecordRefusal(TEXT("click"), Ref, InvalidReason);
		return false;
	}

	return SimulateClick(TEXT("click"), Ref, Widget.ToSharedRef(), ParseMouseButtonKey(Params.Button), Params.bDoubleClick,
		Params.Modifiers.ToModifierKeysState(), Params.Position);
}

bool USlateInspectorToolset::Hover(const FString& Ref, const FSlateInspectorToolsetHoverParams& Params)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> Widget = ResolveRefOrRefuse(TEXT("hover"), Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	FString InvalidReason;
	if (!UE::SlateInspectorToolset::Private::IsNormalizedPoint(Params.Position, TEXT("Position"), InvalidReason))
	{
		RecordRefusal(TEXT("hover"), Ref, InvalidReason);
		return false;
	}

	// In PIE, release any foreign mouse capture so the hover move event hit-tests to this widget.
	FScopedSlateInputRedirect InputRedirect(Widget.ToSharedRef());

	const FVector2D ScreenPoint = UE::SlateInspectorToolset::Private::WidgetScreenPointAt(Widget.ToSharedRef(), Params.Position);
	UE::SlateInspectorToolset::Private::MovePlatformCursorForPointerInput(ScreenPoint);

	FString MissReason;
	if (!UE::SlateInspectorToolset::Private::PointReachesWidget(Widget.ToSharedRef(), ScreenPoint, MissReason))
	{
		RecordRefusal(TEXT("hover"), Ref, MissReason);
		return false;
	}

	// Unlike the other action tools, Hover moves the OS cursor rather than using
	// FScopedSlateDetachedCursor. Restoring Slate's pointer on scope exit makes the next tick
	// synthesize a move back to the real mouse position, so the widget would get OnMouseLeave
	// before any tooltip or hover-opened submenu appears.
	FSlateApplication::Get().SetCursorPos(ScreenPoint);

	// SetCursorPos alone does not update Slate's hover tracking.
	// Send a mouse move event so the widget receives OnMouseEnter and IsHovered() becomes true.
	FModifierKeysState ModifierKeys;
	FPointerEvent MouseMoveEvent(
		0, ScreenPoint, ScreenPoint,
		TSet<FKey>(), FKey(), 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseMoveEvent(MouseMoveEvent);

	return true;
}

FString USlateInspectorToolset::HitTest(const FString& Ref, const FSlateInspectorToolsetHitTestParams& Params)
{
	auto Report = [](bool bReached, int32 Samples, int32 ReachedSamples, const FVector2D& Point, const FString& Reason)
	{
		return FString::Printf(
			TEXT("{\"reached\":%s,\"samples\":%d,\"reachedSamples\":%d,\"x\":%.1f,\"y\":%.1f,\"reason\":\"%s\"}"),
			bReached ? TEXT("true") : TEXT("false"), Samples, ReachedSamples, Point.X, Point.Y,
			*UE::SlateInspectorToolset::Private::EscapeJsonString(Reason));
	};

	if (!FSlateApplication::IsInitialized())
	{
		return Report(false, 0, 0, FVector2D::ZeroVector, TEXT("Slate is not running"));
	}

	// Resolved directly: HitTest reports failures in its result, so it neither logs nor records a refusal.
	const TSharedPtr<SWidget> Widget = FSlateInspectorToolsetRefCache::Get().ResolveRef(Ref);
	if (!Widget.IsValid())
	{
		return Report(false, 0, 0, FVector2D::ZeroVector,
			FString::Printf(TEXT("could not resolve ref '%s'"), *Ref));
	}

	FString InvalidReason;
	if (!UE::SlateInspectorToolset::Private::IsNormalizedPoint(Params.Position, TEXT("Position"), InvalidReason))
	{
		return Report(false, 0, 0, FVector2D::ZeroVector, InvalidReason);
	}

	constexpr int32 MaxGridSide = 16;
	const int32 Side = FMath::Clamp(Params.Grid, 1, MaxGridSide);
	const int32 Samples = Side * Side;
	const FVector2D DefaultPoint = UE::SlateInspectorToolset::Private::WidgetScreenPointAt(
		Widget.ToSharedRef(), Side == 1 ? Params.Position : FSlateInspectorToolsetNormalizedPoint());

	FString FirstReason;
	if (!UE::SlateInspectorToolset::Private::HasArrangedSize(Widget.ToSharedRef(), FirstReason))
	{
		return Report(false, Samples, 0, DefaultPoint, FirstReason);
	}

	const TArray<TSharedRef<SWindow>> Windows = FSlateApplication::Get().GetInteractiveTopLevelWindows();
	int32 ReachedSamples = 0;
	FVector2D FirstMissPoint = FVector2D::ZeroVector;

	for (int32 Row = 0; Row < Side; ++Row)
	{
		for (int32 Column = 0; Column < Side; ++Column)
		{
			// A single sample uses Position. A lattice samples cell centers across the
			// whole widget, inset half a cell from each edge.
			const double SampleX = Side == 1 ? Params.Position.X : (Column + 0.5) / Side;
			const double SampleY = Side == 1 ? Params.Position.Y : (Row + 0.5) / Side;
			const FVector2D Point = UE::SlateInspectorToolset::Private::WidgetScreenPointAt(Widget.ToSharedRef(), SampleX, SampleY);

			// Only the first miss is reported, so skip building the reason for later ones.
			FString* OutReason = FirstReason.IsEmpty() ? &FirstReason : nullptr;
			if (UE::SlateInspectorToolset::Private::PointReachesWidget(Widget.ToSharedRef(), Point, Windows, OutReason))
			{
				++ReachedSamples;
			}
			else if (OutReason)
			{
				FirstMissPoint = Point;
			}
		}
	}

	const bool bReached = ReachedSamples == Samples;
	return Report(bReached, Samples, ReachedSamples, bReached ? DefaultPoint : FirstMissPoint, FirstReason);
}

bool USlateInspectorToolset::Scroll(const FString& Ref, const FSlateInspectorToolsetScrollParams& Params)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> Widget = ResolveRefOrRefuse(TEXT("scroll"), Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	if (Params.Ticks == 0)
	{
		RecordRefusal(TEXT("scroll"), Ref, TEXT("Ticks is 0, so there is nothing to scroll"));
		return false;
	}

	FString InvalidReason;
	if (!UE::SlateInspectorToolset::Private::IsNormalizedPoint(Params.Position, TEXT("Position"), InvalidReason))
	{
		RecordRefusal(TEXT("scroll"), Ref, InvalidReason);
		return false;
	}

	FScopedSlateInputRedirect InputRedirect(Widget.ToSharedRef());

	const FVector2D ScreenPoint = UE::SlateInspectorToolset::Private::WidgetScreenPointAt(Widget.ToSharedRef(), Params.Position);
	UE::SlateInspectorToolset::Private::MovePlatformCursorForPointerInput(ScreenPoint);

	FString MissReason;
	if (!UE::SlateInspectorToolset::Private::PointReachesWidget(Widget.ToSharedRef(), ScreenPoint, MissReason))
	{
		RecordRefusal(TEXT("scroll"), Ref, MissReason);
		return false;
	}

	// Move Slate's pointer without moving the OS cursor, except on Mac.
	FScopedSlateDetachedCursor DetachedCursor;

	const FModifierKeysState ModifierKeys = Params.Modifiers.ToModifierKeysState();
	DetachedCursor.SetCursorPos(ScreenPoint);

	// Send a move first so Slate updates the widget path under the pointer before routing the wheel.
	const FPointerEvent MoveEvent(
		0, ScreenPoint, ScreenPoint, TSet<FKey>(), EKeys::Invalid, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseMoveEvent(MoveEvent);

	// One wheel event per notch, since panels apply one step per event regardless of delta.
	// Clamped so a runaway value cannot stall the game thread.
	constexpr int32 MaxScrollTicks = 100;
	const int32 Notches = FMath::Min(FMath::Abs(Params.Ticks), MaxScrollTicks);
	const float Direction = Params.Ticks < 0 ? -1.f : 1.f;

	for (int32 Notch = 0; Notch < Notches; ++Notch)
	{
		// EKeys::Invalid as the effecting button, matching hardware wheel events from FSlateApplication::OnMouseWheel.
		const FPointerEvent WheelEvent(
			0, ScreenPoint, ScreenPoint, TSet<FKey>(), EKeys::Invalid, Direction, ModifierKeys);
		FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(WheelEvent, /*InGestureEvent*/ nullptr);
	}

	return true;
}

bool USlateInspectorToolset::Type(const FString& Ref, const FString& Text, bool Submit)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> Widget = ResolveRefOrRefuse(TEXT("type"), Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	// Focus the target widget only if neither it nor a child already has focus. HasKeyboardFocus()
	// alone is true only for the exact widget, so it misses a child holding focus (e.g. the inner
	// SEditableText of an SEditableTextBox). Setting focus on the outer widget would take it from
	// the child, ending any edit that commits on focus loss.
	if (!Widget->HasKeyboardFocus() && !Widget->HasFocusedDescendants())
	{
		FSlateApplication::Get().SetKeyboardFocus(Widget, EFocusCause::SetDirectly);

		if (!Widget->HasKeyboardFocus() && !Widget->HasFocusedDescendants())
		{
			RecordRefusal(TEXT("type"), Ref, FString::Printf(
				TEXT("%s did not take keyboard focus, so there is nothing to type into -- it may be disabled or not focusable"),
				*UE::SlateInspectorToolset::Private::DescribeWidget(Widget.ToSharedRef())));
			return false;
		}
	}

	FModifierKeysState ModifierKeys;

	// Send each character as a key char event.
	for (TCHAR Character : Text)
	{
		FCharacterEvent CharEvent(Character, ModifierKeys, 0, false);
		FSlateApplication::Get().ProcessKeyCharEvent(CharEvent);
	}

	if (Submit)
	{
		FKeyEvent KeyDownEvent(EKeys::Enter, ModifierKeys, 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(KeyDownEvent);
		FKeyEvent KeyUpEvent(EKeys::Enter, ModifierKeys, 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyUpEvent(KeyUpEvent);
	}

	return true;
}

bool USlateInspectorToolset::PressKey(const FString& Key)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	// Parse modifier prefixes: "Ctrl+Shift+Alt+Meta+KeyName"
	bool bShift = false;
	bool bControl = false;
	bool bAlt = false;
	bool bCommand = false;
	FString Remaining = Key;

	while (true)
	{
		if (Remaining.StartsWith(TEXT("Shift+"), ESearchCase::IgnoreCase))
		{
			bShift = true;
			Remaining.RightChopInline(6);
		}
		else if (Remaining.StartsWith(TEXT("Ctrl+"), ESearchCase::IgnoreCase) || Remaining.StartsWith(TEXT("Control+"), ESearchCase::IgnoreCase))
		{
			bControl = true;
			Remaining.RightChopInline(Remaining.StartsWith(TEXT("Ctrl+"), ESearchCase::IgnoreCase) ? 5 : 8);
		}
		else if (Remaining.StartsWith(TEXT("Alt+"), ESearchCase::IgnoreCase))
		{
			bAlt = true;
			Remaining.RightChopInline(4);
		}
		else if (Remaining.StartsWith(TEXT("Meta+"), ESearchCase::IgnoreCase) || Remaining.StartsWith(TEXT("Cmd+"), ESearchCase::IgnoreCase))
		{
			bCommand = true;
			Remaining.RightChopInline(Remaining.StartsWith(TEXT("Meta+"), ESearchCase::IgnoreCase) ? 5 : 4);
		}
		else
		{
			break;
		}
	}

	FKey ParsedKey(*Remaining);

	if (!ParsedKey.IsValid())
	{
		UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: Unknown key '{Key}'", Key);
		return false;
	}

	FModifierKeysState ModifierKeys(bShift, bShift, bControl, bControl, bAlt, bAlt, bCommand, bCommand, false);

	// Gamepad keys are routed as controller input so the Slate user index matches
	// the primary player, letting focus-based UIs (CommonUI) treat this like real
	// hardware. Input preprocessors still run first via ProcessKeyDownEvent. There
	// is no OnKeyChar translation for gamepad keys, so down/up is sufficient.
	if (ParsedKey.IsGamepadKey())
	{
		const FInputDeviceId DeviceId = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
		const TOptional<int32> UserIndex = FSlateApplication::Get().GetUserIndexForInputDevice(DeviceId);

		// Mirror FSlateApplication::OnControllerButtonPressed: with no Slate user
		// mapped to the device the event has nowhere to route, so report failure
		// rather than a misleading success.
		if (!UserIndex.IsSet())
		{
			UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: No Slate user mapped to the default input device for gamepad key '{Key}'", Key);
			return false;
		}

		FKeyEvent GamepadDownEvent(ParsedKey, ModifierKeys, DeviceId, false, 0, 0, UserIndex);
		FSlateApplication::Get().ProcessKeyDownEvent(GamepadDownEvent);
		FKeyEvent GamepadUpEvent(ParsedKey, ModifierKeys, DeviceId, false, 0, 0, UserIndex);
		FSlateApplication::Get().ProcessKeyUpEvent(GamepadUpEvent);
		return true;
	}

	FKeyEvent KeyDownEvent(ParsedKey, ModifierKeys, 0, false, 0, 0);
	FSlateApplication::Get().ProcessKeyDownEvent(KeyDownEvent);

	// Some keys are handled via OnKeyChar rather than OnKeyDown (e.g.
	// BackSpace in SEditableText). Normally the OS translates WM_KEYDOWN
	// into WM_CHAR, but since we bypass the OS message loop we must send
	// the character event ourselves. Only send for unmodified keys (Ctrl/Alt
	// combos are handled purely via OnKeyDown).
	if (!bControl && !bAlt && !bCommand)
	{
		static const TMap<FKey, TCHAR> KeyToCharacter = {
			{ EKeys::BackSpace, TCHAR('\b') },
			{ EKeys::Tab,       TCHAR('\t') },
			{ EKeys::Enter,     TCHAR('\r') },
			{ EKeys::Escape,    TCHAR('\x1b') },
		};

		if (const TCHAR* CharCode = KeyToCharacter.Find(ParsedKey))
		{
			FCharacterEvent CharEvent(*CharCode, ModifierKeys, 0, false);
			FSlateApplication::Get().ProcessKeyCharEvent(CharEvent);
		}
	}

	FKeyEvent KeyUpEvent(ParsedKey, ModifierKeys, 0, false, 0, 0);
	FSlateApplication::Get().ProcessKeyUpEvent(KeyUpEvent);

	return true;
}

bool USlateInspectorToolset::Focus(const FString& Ref, int32 UserIndex)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	if (UserIndex < 0)
	{
		RecordRefusal(TEXT("focus"), Ref, FString::Printf(TEXT("UserIndex %d is invalid; it must be >= 0"), UserIndex));
		return false;
	}

	TSharedPtr<SWidget> Widget = ResolveRefOrRefuse(TEXT("focus"), Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	if (!FSlateApplication::Get().SetUserFocus(UserIndex, Widget, EFocusCause::SetDirectly))
	{
		RecordRefusal(TEXT("focus"), Ref, FString::Printf(
			TEXT("Slate did not give focus to %s for user %d -- the user may not exist, or the widget may be disabled or not focusable"),
			*UE::SlateInspectorToolset::Private::DescribeWidget(Widget.ToSharedRef()), UserIndex));
		return false;
	}
	return true;
}

bool USlateInspectorToolset::SelectOption(const FString& Ref, const FString& Value)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> Widget = ResolveRefOrRefuse(TEXT("select"), Ref);
	if (!Widget.IsValid())
	{
		return false;
	}

	TArray<TSharedRef<SWindow>> WindowsBefore;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(WindowsBefore);

	if (!SimulateClick(TEXT("select"), Ref, Widget.ToSharedRef(), EKeys::LeftMouseButton, false))
	{
		return false;
	}

	// Poll: the first tick typically creates the popup window and the second materializes its `SListView` items,
	// but large lists can spill item generation across additional ticks.
	static const FName TextBlockType(TEXT("STextBlock"));
	const TSet<TSharedRef<SWindow>> WindowsBeforeSet(WindowsBefore);
	TSharedPtr<SWidget> MatchingTextBlock;

	constexpr int32 MaxPollTicks = 4;
	for (int32 Iteration = 0; Iteration < MaxPollTicks && !MatchingTextBlock.IsValid(); ++Iteration)
	{
		FSlateApplication::Get().Tick();

		TArray<TSharedRef<SWindow>> VisibleWindows;
		FSlateApplication::Get().GetAllVisibleWindowsOrdered(VisibleWindows);

		for (const TSharedRef<SWindow>& Window : VisibleWindows)
		{
			if (WindowsBeforeSet.Contains(Window))
			{
				continue;
			}

			TArray<TSharedRef<SWidget>> Queue;
			FChildren* WindowChildren = Window->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < WindowChildren->Num(); ++ChildIndex)
			{
				Queue.Add(WindowChildren->GetChildAt(ChildIndex));
			}

			int32 QueueIndex = 0;
			while (QueueIndex < Queue.Num())
			{
				TSharedRef<SWidget> Current = Queue[QueueIndex++];
				if (Current->GetType() == TextBlockType
					&& StaticCastSharedRef<STextBlock>(Current)->GetText().ToString() == Value)
				{
					MatchingTextBlock = Current;
					break;
				}
				FChildren* CurrentChildren = Current->GetChildren();
				for (int32 ChildIndex = 0; ChildIndex < CurrentChildren->Num(); ++ChildIndex)
				{
					Queue.Add(CurrentChildren->GetChildAt(ChildIndex));
				}
			}

			if (MatchingTextBlock.IsValid())
			{
				break;
			}
		}
	}

	if (!MatchingTextBlock.IsValid())
	{
		RecordRefusal(TEXT("select"), Ref, FString::Printf(
			TEXT("no option with text '%s' appeared in a new popup window after clicking the widget"), *Value));
		return false;
	}

	return SimulateClick(TEXT("select"), Ref, MatchingTextBlock.ToSharedRef(), EKeys::LeftMouseButton, false);
}

bool USlateInspectorToolset::Drag(const FString& StartRef, const FString& EndRef, const FSlateInspectorToolsetDragParams& Params)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	TSharedPtr<SWidget> StartWidget = ResolveRefOrRefuse(TEXT("drag"), StartRef);
	if (!StartWidget.IsValid())
	{
		return false;
	}

	// An empty EndRef drags StartWidget itself by MoveBy, e.g. a splitter or slider that captures
	// the pointer on press.
	const bool bDragBySelf = EndRef.IsEmpty();
	const FVector2D MoveBy(Params.MoveByX, Params.MoveByY);
	if (bDragBySelf && MoveBy.IsZero())
	{
		RecordRefusal(TEXT("drag"), StartRef, TEXT("EndRef is empty and MoveBy is (0, 0), so the drag would not move; pass EndRef or a non-zero MoveBy"));
		return false;
	}

	FString InvalidReason;
	if (!UE::SlateInspectorToolset::Private::IsNormalizedPoint(Params.StartPosition, TEXT("StartPosition"), InvalidReason)
		|| (!bDragBySelf && !UE::SlateInspectorToolset::Private::IsNormalizedPoint(Params.EndPosition, TEXT("EndPosition"), InvalidReason)))
	{
		RecordRefusal(TEXT("drag"), StartRef, InvalidReason);
		return false;
	}

	TSharedPtr<SWidget> EndWidget = bDragBySelf ? StartWidget : ResolveRefOrRefuse(TEXT("drag"), EndRef);
	if (!EndWidget.IsValid())
	{
		return false;
	}

	const TSharedPtr<SWindow> StartWindow = FSlateApplication::Get().FindWidgetWindow(StartWidget.ToSharedRef());
	if (!StartWindow.IsValid())
	{
		RecordRefusal(TEXT("drag"), StartRef, TEXT("the drag source is not in any window"));
		return false;
	}

	// In PIE, release any foreign mouse capture so the drag begins on the intended widget.
	FScopedSlateInputRedirect InputRedirect(StartWidget.ToSharedRef());

	const FVector2D StartPosition = UE::SlateInspectorToolset::Private::WidgetScreenPointAt(StartWidget.ToSharedRef(), Params.StartPosition);
	const FVector2D EndPosition = MoveBy + (bDragBySelf
		? StartPosition
		: UE::SlateInspectorToolset::Private::WidgetScreenPointAt(EndWidget.ToSharedRef(), Params.EndPosition));

	UE::SlateInspectorToolset::Private::MovePlatformCursorForPointerInput(StartPosition);

	// Check the source before pressing, so nothing is picked up from the wrong widget.
	FString MissReason;
	if (!UE::SlateInspectorToolset::Private::PointReachesWidget(StartWidget.ToSharedRef(), StartPosition, MissReason))
	{
		RecordRefusal(TEXT("drag"), StartRef, FString::Printf(TEXT("source unreachable: %s"), *MissReason));
		return false;
	}

	// With a target widget, the drop point (including MoveBy) must reach that widget. Without one,
	// the point only needs to be on a window, since a captured drag routes to its captor.
	if (!bDragBySelf)
	{
		if (!UE::SlateInspectorToolset::Private::PointReachesWidget(EndWidget.ToSharedRef(), EndPosition, MissReason))
		{
			RecordRefusal(TEXT("drag"), EndRef, FString::Printf(TEXT("target unreachable: %s"), *MissReason));
			return false;
		}
	}
	else
	{
		FSlateApplication& SlateApp = FSlateApplication::Get();
		const FWidgetPath PathAtDestination = SlateApp.LocateWindowUnderMouse(
			EndPosition, SlateApp.GetInteractiveTopLevelWindows(), /* bIgnoreEnabledStatus */ false, SlateApp.GetUserIndexForMouse());
		if (!PathAtDestination.IsValid())
		{
			RecordRefusal(TEXT("drag"), StartRef, FString::Printf(
				TEXT("destination (%g, %g) is not on any window; MoveBy (%g, %g) took the pointer off-screen"),
				EndPosition.X, EndPosition.Y, MoveBy.X, MoveBy.Y));
			return false;
		}
	}

	// Move Slate's pointer without moving the OS cursor, except on Mac.
	FScopedSlateDetachedCursor DetachedCursor;

	const FModifierKeysState ModifierKeys = Params.Modifiers.ToModifierKeysState();
	TSet<FKey> PressedButtons;
	PressedButtons.Add(EKeys::LeftMouseButton);

	// Move cursor to start, update hover tracking, then press.
	DetachedCursor.SetCursorPos(StartPosition);
	FPointerEvent StartMoveEvent(
		0, StartPosition, StartPosition,
		TSet<FKey>(), EKeys::Invalid, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseMoveEvent(StartMoveEvent);

	FPointerEvent MouseDownEvent(
		0, StartPosition, StartPosition,
		PressedButtons, EKeys::LeftMouseButton, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseButtonDownEvent(StartWindow->GetNativeWindow(), MouseDownEvent);

	// Step the pointer from start to end rather than moving it once, so Slate detects the drag
	// partway and the target receives OnDragOver before the drop. Delta-driven handlers such as
	// splitters and sliders also see a continuous sequence.
	constexpr double DragStepPixels = 16.0;
	constexpr int32 MinDragSteps = 2;
	constexpr int32 MaxDragSteps = 24;
	const double Distance = FVector2D::Distance(StartPosition, EndPosition);
	const int32 StepCount = FMath::Clamp(FMath::CeilToInt32(Distance / DragStepPixels), MinDragSteps, MaxDragSteps);

	FVector2D PreviousPosition = StartPosition;
	for (int32 Step = 1; Step <= StepCount; ++Step)
	{
		// The last step lands exactly on EndPosition, so the final OnDragOver sees the requested point.
		const FVector2D StepPosition = (Step == StepCount)
			? EndPosition
			: FMath::Lerp(StartPosition, EndPosition, static_cast<double>(Step) / StepCount);

		// Set before the event so handlers reading FSlateApplication::GetCursorPos() see the same point.
		DetachedCursor.SetCursorPos(StepPosition);
		FPointerEvent MouseMoveEvent(
			0, StepPosition, PreviousPosition,
			PressedButtons, EKeys::Invalid, 0.0f, ModifierKeys);
		FSlateApplication::Get().ProcessMouseMoveEvent(MouseMoveEvent);

		PreviousPosition = StepPosition;
	}

	// Release at end position.
	FPointerEvent MouseUpEvent(
		0, EndPosition, EndPosition,
		TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, ModifierKeys);
	FSlateApplication::Get().ProcessMouseButtonUpEvent(MouseUpEvent);

	return true;
}

// -- Window tools -----------------------------------------------------

FString USlateInspectorToolset::Windows(const FString& Action, int32 Index, int32 Width, int32 Height, const FString& Ref)
{
	if (!FSlateApplication::IsInitialized())
	{
		return TEXT("Error: Slate not initialized");
	}

	TArray<TSharedRef<SWindow>> VisibleWindows;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(VisibleWindows);

	if (Action.Equals(TEXT("list"), ESearchCase::IgnoreCase))
	{
		const TSharedPtr<SWindow> ActiveWindow = FSlateApplication::Get().GetActiveTopLevelWindow();

		FString Result = TEXT("[");
		for (int32 WindowIndex = 0; WindowIndex < VisibleWindows.Num(); ++WindowIndex)
		{
			const TSharedRef<SWindow>& Window = VisibleWindows[WindowIndex];
			if (WindowIndex > 0)
			{
				Result += TEXT(", ");
			}
			FString Title = UE::SlateInspectorToolset::Private::EscapeJsonString(Window->GetTitle().ToString());

			// Same "w" prefix and ref cache as the snapshot renderer, so a window has one ref in both.
			FString WindowRef = FSlateInspectorToolsetRefCache::Get().GetOrAssignRef(Window, TEXT("w"));

			const FVector2D Position = Window->GetPositionInScreen();
			const FVector2D SizeInScreen = Window->GetSizeInScreen();

			Result += FString::Printf(
				TEXT("{\"index\": %d, \"ref\": \"%s\", \"title\": \"%s\", \"active\": %s, \"regular\": %s, \"x\": %d, \"y\": %d, \"width\": %d, \"height\": %d}"),
				WindowIndex,
				*WindowRef,
				*Title,
				(ActiveWindow == Window) ? TEXT("true") : TEXT("false"),
				Window->IsRegularWindow() ? TEXT("true") : TEXT("false"),
				FMath::RoundToInt32(Position.X),
				FMath::RoundToInt32(Position.Y),
				FMath::RoundToInt32(SizeInScreen.X),
				FMath::RoundToInt32(SizeInScreen.Y));
		}
		Result += TEXT("]");
		return Result;
	}

	// When Ref is given, it selects the window and Index is ignored. "list" never uses it,
	// so it is resolved only for the index-based actions below.
	if (!Ref.IsEmpty())
	{
		const TSharedPtr<SWidget> Widget = FSlateInspectorToolsetRefCache::Get().ResolveRef(Ref);
		if (!Widget.IsValid())
		{
			return FString::Printf(TEXT("Error: Ref '%s' is stale or unknown; call Windows(\"list\") for current refs."), *Ref);
		}

		// Ref may name any widget; it resolves to the window containing it.
		const TSharedPtr<SWindow> Named = FSlateApplication::Get().FindWidgetWindow(Widget.ToSharedRef());
		if (!Named.IsValid())
		{
			return FString::Printf(TEXT("Error: Ref '%s' is not in any window."), *Ref);
		}

		Index = VisibleWindows.IndexOfByPredicate(
			[&Named](const TSharedRef<SWindow>& Window) { return Window == Named; });
		if (Index == INDEX_NONE)
		{
			return FString::Printf(
				TEXT("Error: the window holding ref '%s' ('%s') is not in the visible window list."),
				*Ref, *Named->GetTitle().ToString());
		}
	}

	if (Action.Equals(TEXT("select"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < VisibleWindows.Num())
		{
			VisibleWindows[Index]->BringToFront();
			FSlateApplication::Get().SetAllUserFocus(VisibleWindows[Index], EFocusCause::SetDirectly);
			return TEXT("OK");
		}
		return FString::Printf(TEXT("Error: Window index %d out of range (0..%d)"), Index, VisibleWindows.Num() - 1);
	}

	if (Action.Equals(TEXT("close"), ESearchCase::IgnoreCase))
	{
		if (Index >= 0 && Index < VisibleWindows.Num())
		{
			VisibleWindows[Index]->RequestDestroyWindow();
			return TEXT("OK");
		}
		return FString::Printf(TEXT("Error: Window index %d out of range (0..%d)"), Index, VisibleWindows.Num() - 1);
	}

	const bool bResize = Action.Equals(TEXT("resize"), ESearchCase::IgnoreCase);
	const bool bMaximize = Action.Equals(TEXT("maximize"), ESearchCase::IgnoreCase);
	if (bResize || bMaximize)
	{
		if (Index < 0 || Index >= VisibleWindows.Num())
		{
			return FString::Printf(TEXT("Error: Window index %d out of range (0..%d)"), Index, VisibleWindows.Num() - 1);
		}

		FVector2D NewSize(static_cast<double>(Width), static_cast<double>(Height));
		FVector2D NewPosition = FVector2D::ZeroVector;
		if (bMaximize)
		{
			// Resize to the primary work area rather than calling SWindow::Maximize(), which needs a native
			// window and so does nothing under -RenderOffScreen.
			FDisplayMetrics DisplayMetrics;
			FDisplayMetrics::RebuildDisplayMetrics(DisplayMetrics);
			const FPlatformRect& WorkArea = DisplayMetrics.PrimaryDisplayWorkAreaRect;
			NewSize.X = WorkArea.Right - WorkArea.Left;
			NewSize.Y = WorkArea.Bottom - WorkArea.Top;
			// The work area excludes taskbars, so its origin is not (0, 0) when one is on the top or left.
			NewPosition = FVector2D(WorkArea.Left, WorkArea.Top);
		}

		if (NewSize.X < 1.0 || NewSize.Y < 1.0)
		{
			return TEXT("Error: resize needs a positive Width and Height.");
		}

		// ReshapeWindow rather than Resize, so the window is also moved back on screen.
		const TSharedRef<SWindow>& Window = VisibleWindows[Index];
		Window->ReshapeWindow(bMaximize ? NewPosition : Window->GetPositionInScreen(), NewSize);

		const FVector2D Applied = Window->GetSizeInScreen();
		return FString::Printf(TEXT("{\"width\": %d, \"height\": %d}"),
			FMath::RoundToInt32(Applied.X), FMath::RoundToInt32(Applied.Y));
	}

	return TEXT("Error: Unknown action. Use 'list', 'select', 'close', 'resize' or 'maximize'.");
}

// -- Wait tool --------------------------------------------------------

bool USlateInspectorToolset::WaitFor(const FString& Text, const FString& TextGone)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}

	const bool bWaitForAppear = !Text.IsEmpty();
	const bool bWaitForDisappear = !TextGone.IsEmpty();

	if (!bWaitForAppear && !bWaitForDisappear)
	{
		return true;
	}

	// Walk the widget tree looking for text without rendering a full snapshot,
	// which would be unnecessary overhead for a simple text presence check.
	bool bFoundText = false;
	bool bFoundTextGone = false;

	TArray<TSharedRef<SWindow>> Windows;
	FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);

	TFunction<void(TSharedRef<SWidget>)> Walk = [&](TSharedRef<SWidget> Widget)
	{
		// Early out if both conditions already determined.
		if ((!bWaitForAppear || bFoundText) && (!bWaitForDisappear || bFoundTextGone))
		{
			return;
		}

		FString WidgetText;
		static const FName TextBlockType(TEXT("STextBlock"));
		if (Widget->GetType() == TextBlockType)
		{
			WidgetText = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
		}
#if WITH_ACCESSIBILITY
		if (WidgetText.IsEmpty())
		{
			WidgetText = Widget->GetAccessibleText(EAccessibleType::Main).ToString();
		}
#endif

		if (!WidgetText.IsEmpty())
		{
			if (bWaitForAppear && WidgetText.Contains(Text))
			{
				bFoundText = true;
			}
			if (bWaitForDisappear && WidgetText.Contains(TextGone))
			{
				bFoundTextGone = true;
			}
		}

		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			Walk(Children->GetChildAt(Index));
		}
	};

	for (const TSharedRef<SWindow>& Window : Windows)
	{
		Walk(Window);
	}

	bool bAppearConditionMet = !bWaitForAppear || bFoundText;
	bool bDisappearConditionMet = !bWaitForDisappear || !bFoundTextGone;

	return bAppearConditionMet && bDisappearConditionMet;
}

// -- Form tool --------------------------------------------------------

bool USlateInspectorToolset::FillForm(const TArray<FSlateInspectorToolsetFormField>& Fields)
{
	bool bAllSuccess = true;

	for (const FSlateInspectorToolsetFormField& Field : Fields)
	{
		bool bFieldSuccess = false;

		if (Field.FieldType.Equals(TEXT("textbox"), ESearchCase::IgnoreCase))
		{
			bFieldSuccess = Type(Field.Ref, Field.Value, false);
		}
		else if (Field.FieldType.Equals(TEXT("checkbox"), ESearchCase::IgnoreCase))
		{
			// Click the checkbox if the desired state differs from the current state.
			TSharedPtr<SWidget> Widget = ResolveRefOrWarn(Field.Ref);
			static const FName CheckBoxType(TEXT("SCheckBox"));
			if (Widget.IsValid() && Widget->GetType() == CheckBoxType)
			{
				TSharedRef<SCheckBox> CheckBox = StaticCastSharedRef<SCheckBox>(Widget.ToSharedRef());
				bool bDesiredChecked = Field.Value.Equals(TEXT("true"), ESearchCase::IgnoreCase);
				bool bCurrentlyChecked = CheckBox->IsChecked();
				if (bDesiredChecked != bCurrentlyChecked)
				{
					bFieldSuccess = Click(Field.Ref);
				}
				else
				{
					bFieldSuccess = true; // Already in desired state.
				}
			}
			else if (Widget.IsValid())
			{
				UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: Widget '{Ref}' is not an SCheckBox", Field.Ref);
			}
		}
		else if (Field.FieldType.Equals(TEXT("combobox"), ESearchCase::IgnoreCase))
		{
			bFieldSuccess = SelectOption(Field.Ref, Field.Value);
		}
		else
		{
			UE_LOGFMT(LogSlateInspectorToolset, Warning, "SlateInspectorToolset: Unknown field type '{FieldType}'", Field.FieldType);
		}

		if (!bFieldSuccess)
		{
			bAllSuccess = false;
		}
	}

	return bAllSuccess;
}

bool USlateInspectorToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
