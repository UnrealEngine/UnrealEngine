// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Debugging/SlateDebugging.h"

#if WITH_AUTOMATION_WORKER && WITH_SLATE_DEBUGGING

#include "Application/SlateWindowHelper.h"
#include "FastUpdate/SlateInvalidationRoot.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Input/HittestGrid.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/Geometry.h"
#include "Layout/Visibility.h"
#include "Layout/WidgetPath.h"
#include "Misc/AssertionMacros.h"
#include "Rendering/DrawElements.h"
#include "SlateGlobals.h"
#include "SlateWidgetTestHelpers.h"
#include "Styling/WidgetStyle.h"
#include "Templates/UnrealTemplate.h"
#include "Types/PaintArgs.h"
#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateVisibilityDuringPaintTest, "Slate.Invalidation.VisibilityChangedDuringPaint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::LowPriority | EAutomationTestFlags::EngineFilter)

namespace UE::Slate::Test::VisibilityDuringPaint
{
	/** The three tree walks that re-evaluate a visibility attribute while the invalidation root is painting. */
	enum class EWalk
	{
		/** What FSlateApplication::SetUserFocus does to resolve the widget it is focusing. */
		FocusPath,
		/** What STableViewBase::FindChildUnderPosition does to arrange a subtree outside the regular Paint/Tick. */
		ArrangeChildren,
		/** What FSlateUser does to turn its stored weak focus path back into a live FWidgetPath. */
		WeakWidgetPath,
	};

	/** The two widget path implementations, selected by the GSlateFastWidgetPath global. */
	enum class EWidgetPathMode
	{
		Fast,
		Legacy,
	};

	struct FTestCase
	{
		EWalk Walk = EWalk::FocusPath;
		EVisibility FromVisibility = EVisibility::Collapsed;
		EVisibility ToVisibility = EVisibility::Visible;
		EWidgetPathMode WidgetPathMode = EWidgetPathMode::Legacy;
	};

	const TCHAR* LexToString(ESlateInvalidationPaintType PaintType)
	{
		switch (PaintType)
		{
		case ESlateInvalidationPaintType::Slow:	return TEXT("slow");
		case ESlateInvalidationPaintType::Fast:	return TEXT("fast");
		default:								return TEXT("neither");
		}
	}

	const TCHAR* LexToString(EWalk Walk)
	{
		switch (Walk)
		{
		case EWalk::FocusPath:			return TEXT("the focus path");
		case EWalk::ArrangeChildren:	return TEXT("arrange children");
		case EWalk::WeakWidgetPath:		return TEXT("the weak widget path");
		default:						return TEXT("unknown");
		}
	}

	const TCHAR* LexToString(EWidgetPathMode WidgetPathMode)
	{
		switch (WidgetPathMode)
		{
		case EWidgetPathMode::Fast:		return TEXT("fast");
		case EWidgetPathMode::Legacy:	return TEXT("legacy");
		default:						return TEXT("unknown");
		}
	}

	/**
	 * The widget whose Visibility the test changes.
	 * It holds a child so it is never the last widget in a path. FWeakWidgetPath::ToWidgetPath
	 * only re-polls a path entry that has another entry below it.
	 */
	class STargetWidget : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STargetWidget) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			InnerWidget = SNew(SSpacer).Size(FVector2D(50.0, 50.0));

			ChildSlot
			[
				InnerWidget.ToSharedRef()
			];
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			++PaintCount;
			return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
		}

		mutable int32 PaintCount = 0;
		TSharedPtr<SWidget> InnerWidget;
	};

	/**
	 * Ticks inside the invalidation root's paint, changes the STargetWidget's visibility, then walks the tree to it.
	 * Must be the target's direct parent. ArrangeChildren only re-polls direct children, so
	 * nesting the target any deeper stops the test reproducing without failing it.
	 */
	class SParentWidget : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SParentWidget) {}
			SLATE_ARGUMENT_DEFAULT(EWalk, Walk) = EWalk::FocusPath;
			SLATE_ARGUMENT_DEFAULT(EVisibility, CurrentVisibility) = EVisibility::Collapsed;
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			SetCanTick(true);
			Walk = InArgs._Walk;
			CurrentVisibility = InArgs._CurrentVisibility;
			NextVisibility = CurrentVisibility;

			TargetWidget = SNew(STargetWidget)
				// The Visibility has to be bound. Only a bound attribute is re-polled by the tree walk.
				.Visibility_Lambda(
				[this]()
				{
					return CurrentVisibility;
				});

			ChildSlot
			[
				TargetWidget.ToSharedRef()
			];
		}

		void ArmTransition(EVisibility InNext)
		{
			// Tick skips the walk when the two match, in which case the test would pass without testing anything.
			ensure(CurrentVisibility != InNext);
			NextVisibility = InNext;
			bWalkReachedTarget = false;
			bWalkInvalidatedTarget = false;
			TargetWidget->PaintCount = 0;
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
			if (CurrentVisibility == NextVisibility)
			{
				return;
			}
			// The new visibility takes effect the next time the Visibility attribute is polled, not now.
			CurrentVisibility = NextVisibility;

			TSharedPtr<SWindow> Window = WeakWindow.Pin();
			check(Window);

			// Needed below by FSlateDebugging::WidgetInvalidateEvent to ensure this widget is invalidated as expected
			TGuardValue<bool> WalkGuard(bWalkIsRunning, true);
			switch (Walk)
			{
			case EWalk::FocusPath:
			{
				TArray<TSharedRef<SWindow>> WindowsToSearch = { Window.ToSharedRef() };
				FWidgetPath FoundPath;
				// FSlateApplication::SetUserFocus reaches this same call. Calling it directly keeps the test off the application's window list.
				bWalkReachedTarget = FSlateWindowHelper::FindPathToWidget(WindowsToSearch, TargetWidget.ToSharedRef(), FoundPath, EVisibility::Visible);
				break;
			}
			case EWalk::ArrangeChildren:
			{
				FArrangedChildren ArrangedChildren(EVisibility::Visible);
				// The visibility will also be updated when bUpdateAttributes is set to true
				ArrangeChildren(AllottedGeometry, ArrangedChildren, /*bUpdateAttributes*/ true);
				bWalkReachedTarget = ArrangedChildren.Num() > 0;
				break;
			}
			case EWalk::WeakWidgetPath:
			{
				FWidgetPath ResolvedPath;
				// The target can hold any visibility here, so the path has to resolve with EVisibility::All.
				const FWeakWidgetPath::EPathResolutionResult::Result Result = WeakPathToInnerWidget.ToWidgetPath(ResolvedPath, FWeakWidgetPath::EInterruptedPathHandling::Truncate, nullptr, EVisibility::All);
				bWalkReachedTarget = Result == FWeakWidgetPath::EPathResolutionResult::Live;
				break;
			}
			}
		}

		EWalk Walk = EWalk::FocusPath;
		EVisibility CurrentVisibility = EVisibility::Collapsed;
		EVisibility NextVisibility = EVisibility::Collapsed;
		TWeakPtr<SWindow> WeakWindow;
		TSharedPtr<STargetWidget> TargetWidget;
		FWeakWidgetPath WeakPathToInnerWidget;
		bool bWalkIsRunning = false;
		bool bWalkReachedTarget = false;
		bool bWalkInvalidatedTarget = false;
	};

	void RunCase(FAutomationTestBase& Test, const FTestCase& Case)
	{
		TSharedRef<SParentWidget> ParentWidget = SNew(SParentWidget)
			.Walk(Case.Walk)
			.CurrentVisibility(Case.FromVisibility);

		TSharedRef<SInvalidationPanel> Panel = SNew(SInvalidationPanel)
		[
			ParentWidget
		];
		Panel->SetCanCache(true);
		if (!Panel->GetCanCache())
		{
			Test.AddWarning(TEXT("Skipped: requires Slate.EnableInvalidationPanels to be on."));
			return;
		}

		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2f(200.0f, 200.0f));
		Window->SetContent(Panel);
		ParentWidget->WeakWindow = Window;

		const FString CaseName = FString::Printf(TEXT("%s on the %s widget path"), LexToString(Case.Walk), LexToString(Case.WidgetPathMode));

		const FGeometry RootGeometry = FGeometry::MakeRoot(FVector2f(200.0f, 200.0f), FSlateLayoutTransform());
		FHittestGrid HittestGrid;
		HittestGrid.SetHittestArea(FVector2f::ZeroVector, FVector2f(200.0f, 200.0f));

		auto PrepassAndPaint = [&Window, &Panel, &HittestGrid, &RootGeometry, ParentWidget]()
		{
			// ProcessInvalidation runs in SInvalidationPanel::CustomPrepass, so the prepass has to run before each paint
			Window->SlatePrepass(1.0f);

			// We want to ensure the widget was invalidated, so we listen to WidgetInvalidateEvent
			FDelegateHandle InvalidateHandle = FSlateDebugging::WidgetInvalidateEvent.AddLambda(
				[ParentWidget](const FSlateDebuggingInvalidateArgs& Args)
				{
					if (ParentWidget->bWalkIsRunning
						&& Args.WidgetInvalidated == ParentWidget->TargetWidget.Get()
						&& EnumHasAnyFlags(Args.InvalidateWidgetReason, EInvalidateWidgetReason::Visibility))
					{
						ParentWidget->bWalkInvalidatedTarget = true;
					}
				});

			// The automation framework reports an ensure as a test error, so the paint below needs no assert.
			// An ensure only reports once per process, so an earlier hit would let this paint pass silently.
			ResetEnsureState();

			WidgetHelpers::PaintInvalidationRoot(Window, Panel, HittestGrid, RootGeometry);

			FSlateDebugging::WidgetInvalidateEvent.Remove(InvalidateHandle);
		};

		auto CheckPaint = [&Test, &Panel, &CaseName, &Case, ParentWidget](EVisibility PreviousVisibility, EVisibility NewVisibility, ESlateInvalidationPaintType ExpectedPaintType)
		{
			const FString Where = FString::Printf(TEXT("%s, %s -> %s, %s paint"),
				*CaseName,
				*PreviousVisibility.ToString(),
				*NewVisibility.ToString(),
				LexToString(ExpectedPaintType));

			Test.AddErrorIfFalse(Panel->GetLastPaintType() == ExpectedPaintType,
				FString::Printf(TEXT("%s: the invalidation root took the %s path instead of the expected %s path."),
					*Where,
					LexToString(Panel->GetLastPaintType()),
					LexToString(ExpectedPaintType)));

			const bool bTargetEndsVisible = NewVisibility.IsVisible();
			// The weak path resolves with EVisibility::All, so it reaches the target whatever the new visibility is.
			const bool bExpectWalkReachesTarget = Case.Walk == EWalk::WeakWidgetPath || bTargetEndsVisible;

			Test.AddErrorIfFalse(ParentWidget->bWalkReachedTarget == bExpectWalkReachesTarget,
				FString::Printf(TEXT("%s: the walk %s the target."),
					*Where,
					ParentWidget->bWalkReachedTarget ? TEXT("reached") : TEXT("did not reach")));
			// The ensure only fires on a widget that paints, so a target that never painted did not test anything.
			Test.AddErrorIfFalse((ParentWidget->TargetWidget->PaintCount > 0) == bTargetEndsVisible,
				FString::Printf(TEXT("%s: the target painted %d times."),
					*Where,
					ParentWidget->TargetWidget->PaintCount));
			// The ensure only reports a change that crosses the visible line, so this check is what covers the rest.
			Test.AddErrorIfFalse(ParentWidget->bWalkInvalidatedTarget,
				FString::Printf(TEXT("%s: the walk did not invalidate the target's visibility."),
					*Where));
		};

		// This walk resolves a stored path instead of searching for one. FSlateUser does the same when
		// it turns its weak focus path back into a live FWidgetPath. The test therefore has to capture
		// a path before the paint, and only this walk needs one.
		if (Case.Walk == EWalk::WeakWidgetPath)
		{
			TArray<TSharedRef<SWindow>> WindowsToSearch = { Window };
			FWidgetPath PathToInnerWidget;
			// The target can start on any visibility, so the path has to be built with EVisibility::All.
			if (!FSlateWindowHelper::FindPathToWidget(WindowsToSearch, ParentWidget->TargetWidget->InnerWidget.ToSharedRef(), PathToInnerWidget, EVisibility::All))
			{
				Test.AddError(FString::Printf(TEXT("%s: could not build the path to the inner widget while the target was %s."), *CaseName, *Case.FromVisibility.ToString()));
				return;
			}
			ParentWidget->WeakPathToInnerWidget = FWeakWidgetPath(PathToInnerWidget);
		}

		// Widgets were just created, this will run in Slow Path
		ParentWidget->ArmTransition(Case.ToVisibility);
		PrepassAndPaint();
		CheckPaint(Case.FromVisibility, Case.ToVisibility, ESlateInvalidationPaintType::Slow);

		// The paint above dirties the panel's prepass, which forces one more slow paint
		PrepassAndPaint();

		// Widgets are now settled, this will run in Fast Path
		ParentWidget->ArmTransition(Case.FromVisibility); // We run the visibility change in the opposite direction for Fast Path
		// A widget only ticks on the fast path if it is going to repaint
		ParentWidget->Invalidate(EInvalidateWidgetReason::Paint);
		PrepassAndPaint();
		CheckPaint(Case.ToVisibility, Case.FromVisibility, ESlateInvalidationPaintType::Fast);
	}
}

bool FSlateVisibilityDuringPaintTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::VisibilityDuringPaint;

	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("Skipped: requires an initialized Slate application."));
		return true;
	}

	// Only the ensure reports the bug, so with ensures off the test would pass with the bug still present.
	if (!FPlatformMisc::IsEnsureAllowed())
	{
		AddWarning(TEXT("Skipped: ensures are not allowed in this configuration."));
		return true;
	}

	// Under global invalidation SInvalidationPanel::GetCanCache() is false, so the panel never becomes its own invalidation root
	if (GSlateEnableGlobalInvalidation)
	{
		AddWarning(TEXT("Skipped: requires Slate.EnableGlobalInvalidation to be off."));
		return true;
	}

	// FSlateWindowHelper::FindPathToWidget and FWeakWidgetPath::ToWidgetPath each have a fast and a legacy implementation,
	// so every case runs once with GSlateFastWidgetPath on and once with it off.
	// EWalk::ArrangeChildren does not read the global today, so its two runs are duplicates. They are cheap, and they cover the day it does.
	const EWidgetPathMode WidgetPathModes[] = { EWidgetPathMode::Fast, EWidgetPathMode::Legacy };
	const EWalk Walks[] = { EWalk::FocusPath, EWalk::ArrangeChildren, EWalk::WeakWidgetPath };
	const EVisibility Visibilities[] =
	{
		EVisibility::Visible,
		EVisibility::Collapsed,
		EVisibility::Hidden,
		EVisibility::HitTestInvisible,
		EVisibility::SelfHitTestInvisible,
	};

	TArray<FTestCase> Cases;
	for (EWidgetPathMode WidgetPathMode : WidgetPathModes)
	{
		for (EWalk Walk : Walks)
		{
			for (const EVisibility& FromVisibility : Visibilities)
			{
				for (const EVisibility& ToVisibility : Visibilities)
				{
					if (FromVisibility != ToVisibility)
					{
						Cases.Add(FTestCase{ Walk, FromVisibility, ToVisibility, WidgetPathMode });
					}
				}
			}
		}
	}

	AddInfo(TEXT("This test calls ResetEnsureState between paints which re-arms every ensure in the process. An ensure that already reported can report again."));

	for (const FTestCase& Case : Cases)
	{
		TGuardValue<bool> FastWidgetPathGuard(GSlateFastWidgetPath, Case.WidgetPathMode == EWidgetPathMode::Fast);
		RunCase(*this, Case);
	}

	return true;
}

#endif //WITH_AUTOMATION_WORKER && WITH_SLATE_DEBUGGING
