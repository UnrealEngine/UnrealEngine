// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Debugging/SlateDebugging.h"

#if WITH_AUTOMATION_WORKER && WITH_SLATE_DEBUGGING

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "FastUpdate/SlateInvalidationRoot.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Layout/ArrangedWidget.h"
#include "Layout/Geometry.h"
#include "Layout/Visibility.h"
#include "Math/Vector2D.h"
#include "Misc/Attribute.h"
#include "SlateGlobals.h"
#include "SlateWidgetTestHelpers.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/InvalidateWidgetReason.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/SWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateHittestGridVisibilityWithChildOrderTest, "Slate.Invalidation.HittestGridVisibilityWithChildOrder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::LowPriority | EAutomationTestFlags::EngineFilter)

namespace UE::Slate::Test::HittestGridVisibilityWithChildOrder
{
	/** Which widget is the invalidation root. Both run the same FSlateInvalidationRoot code, but only one of them is a root at a time. */
	enum class EInvalidationRoot
	{
		/** An SInvalidationPanel, which is only a root while global invalidation is off. */
		InvalidationPanel,
		/** The SWindow, which is only a root while global invalidation is on. */
		Window,
	};

	/** How the visibility of the widget is changed. */
	enum class EVisibilitySource
	{
		/** SWidget::SetVisibility, which invalidates the widget. */
		SetVisibility,
		/** A bound attribute, which is only noticed the next time the attribute is polled. */
		BoundAttribute,
	};

	/** Which widget gets a new child in the same frame as the visibility change. */
	enum class EHierarchyChange
	{
		/** No hierarchy change. This is the control and has to pass with or without the fix. */
		None,
		/** The direct parent of the widget that changes visibility. */
		DirectParent,
		/** The parent of the direct parent. */
		GrandParent,
	};

	/** Whether the target is under a nested invalidation root. A nested root appends its own grid to the grid of the root above it. */
	enum class ENestedRoot
	{
		/** The target is a child of the widget that changes visibility. */
		None,
		/** The target is under a nested root, which is a child of the widget that changes visibility. */
		ChildOfChangedWidget,
		/** The target is under a nested root, which is the widget that changes visibility. */
		ChangedWidget,
	};

	struct FTestCase
	{
		EInvalidationRoot InvalidationRoot = EInvalidationRoot::InvalidationPanel;
		EVisibility NewVisibility = EVisibility::Collapsed;
		EVisibilitySource VisibilitySource = EVisibilitySource::SetVisibility;
		EHierarchyChange HierarchyChange = EHierarchyChange::None;
		ENestedRoot NestedRoot = ENestedRoot::None;
	};

	const TCHAR* LexToString(EInvalidationRoot InvalidationRoot)
	{
		switch (InvalidationRoot)
		{
		case EInvalidationRoot::InvalidationPanel:	return TEXT("an invalidation panel root");
		case EInvalidationRoot::Window:				return TEXT("a window root");
		default:									return TEXT("unknown");
		}
	}

	const TCHAR* LexToString(EVisibilitySource VisibilitySource)
	{
		switch (VisibilitySource)
		{
		case EVisibilitySource::SetVisibility:	return TEXT("SetVisibility");
		case EVisibilitySource::BoundAttribute:	return TEXT("a bound attribute");
		default:								return TEXT("unknown");
		}
	}

	const TCHAR* LexToString(EHierarchyChange HierarchyChange)
	{
		switch (HierarchyChange)
		{
		case EHierarchyChange::None:			return TEXT("no hierarchy change");
		case EHierarchyChange::DirectParent:	return TEXT("a child added to the direct parent");
		case EHierarchyChange::GrandParent:		return TEXT("a child added to the grandparent");
		default:								return TEXT("unknown");
		}
	}

	const TCHAR* LexToString(ENestedRoot NestedRoot)
	{
		switch (NestedRoot)
		{
		case ENestedRoot::None:					return TEXT("no nested root");
		case ENestedRoot::ChildOfChangedWidget:	return TEXT("a nested root under the changed widget");
		case ENestedRoot::ChangedWidget:		return TEXT("a nested root as the changed widget");
		default:								return TEXT("unknown");
		}
	}

	void RunCase(FAutomationTestBase& Test, const FTestCase& Case)
	{
		const FString CaseName = FString::Printf(TEXT("Visible -> %s through %s with %s and %s under %s"),
			*Case.NewVisibility.ToString(),
			LexToString(Case.VisibilitySource),
			LexToString(Case.HierarchyChange),
			LexToString(Case.NestedRoot),
			LexToString(Case.InvalidationRoot));

		const bool bWindowIsRoot = Case.InvalidationRoot == EInvalidationRoot::Window;
		// The window reads the global every time it is asked whether it is a root, so it has to hold until the window is destroyed.
		// The global is set directly because the cvar would also invalidate every other window of the application.
		TGuardValue<bool> GlobalInvalidationGuard(GSlateEnableGlobalInvalidation, bWindowIsRoot ? true : GSlateEnableGlobalInvalidation);

		// Shared with the bound attribute so the test can change what it returns.
		TSharedRef<EVisibility> BoundVisibility = MakeShared<EVisibility>(EVisibility::Visible);

		// The widget a click would land on. It has to stay out of reach once the changed widget stops its children from being hit-tested.
		TSharedRef<SWidget> TargetWidget = SNew(SSpacer)
			.Visibility(EVisibility::Visible)
			.Size(FVector2D(50.0, 50.0));

		TAttribute<EVisibility> ChangedVisibility = EVisibility::Visible;
		if (Case.VisibilitySource == EVisibilitySource::BoundAttribute)
		{
			ChangedVisibility = TAttribute<EVisibility>::CreateLambda(
				[BoundVisibility]()
				{
					return *BoundVisibility;
				});
		}

		// The widget whose visibility changes.
		TSharedPtr<SWidget> ChangedWidget;
		TSharedPtr<SInvalidationPanel> NestedPanel;
		switch (Case.NestedRoot)
		{
		case ENestedRoot::None:
			ChangedWidget = SNew(SBox)
				.Visibility(ChangedVisibility)
				[
					TargetWidget
				];
			break;
		case ENestedRoot::ChildOfChangedWidget:
			ChangedWidget = SNew(SBox)
				.Visibility(ChangedVisibility)
				[
					SAssignNew(NestedPanel, SInvalidationPanel)
					.Visibility(EVisibility::Visible)
					[
						TargetWidget
					]
				];
			break;
		case ENestedRoot::ChangedWidget:
			ChangedWidget = SAssignNew(NestedPanel, SInvalidationPanel)
				.Visibility(ChangedVisibility)
				[
					TargetWidget
				];
			break;
		}

		if (NestedPanel)
		{
			NestedPanel->SetCanCache(true);
		}

		TSharedRef<SVerticalBox> DirectParentWidget = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				ChangedWidget.ToSharedRef()
			];

		TSharedRef<SVerticalBox> GrandParentWidget = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				DirectParentWidget
			];

		// A hit test gives up on a grid that has no widget of its own, even when the grids appended to it have some.
		// The window is always in its grid, so the outer box stands in for it here.
		// The fixed size of the inner box stops the layout invalidation there. Reaching the root would switch it to the slow path, which repaints everything and hides the bug.
		TSharedRef<SWidget> Content = SNew(SBox)
			.Visibility(EVisibility::Visible)
			[
				SNew(SBox)
				.WidthOverride(200.0f)
				.HeightOverride(200.0f)
				[
					GrandParentWidget
				]
			];

		TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2f(200.0f, 200.0f));

		const FGeometry RootGeometry = FGeometry::MakeRoot(FVector2f(200.0f, 200.0f), FSlateLayoutTransform());
		FHittestGrid WindowHittestGrid;
		WindowHittestGrid.SetHittestArea(FVector2f::ZeroVector, FVector2f(200.0f, 200.0f));

		TSharedPtr<SInvalidationPanel> Panel;
		const FSlateInvalidationRoot* InvalidationRoot = nullptr;
		if (bWindowIsRoot)
		{
			Window->SetAllowFastUpdate(true);
			Window->SetContent(Content);
			InvalidationRoot = Window->Advanced_AsInvalidationRoot();
		}
		else
		{
			Panel = SNew(SInvalidationPanel)
			[
				Content
			];
			Panel->SetCanCache(true);
			if (!Panel->GetCanCache())
			{
				Test.AddWarning(TEXT("Skipped: requires Slate.EnableInvalidationPanels to be on."));
				return;
			}
			Window->SetContent(Panel.ToSharedRef());
			InvalidationRoot = Panel.Get();
		}

		if (!InvalidationRoot || !InvalidationRoot->GetHittestGrid())
		{
			Test.AddError(FString::Printf(TEXT("%s: the root widget is not an invalidation root."), *CaseName));
			return;
		}

		// What FSlateApplication does for a window each frame before it paints.
		auto ProcessInvalidationAndPrepass = [&Window, bWindowIsRoot]()
		{
			if (bWindowIsRoot)
			{
				Window->ProcessWindowInvalidation();
			}
			// The panel processes its invalidations in SInvalidationPanel::CustomPrepass.
			Window->SlatePrepass(1.0f);
		};

		auto Paint = [&Window, &Panel, &WindowHittestGrid, &RootGeometry]()
		{
			WidgetHelpers::PaintInvalidationRoot(Window, Panel, WindowHittestGrid, RootGeometry);
		};

		// The widgets under a root are added to the root's own grid. The panel appends its grid to the grid it is painted with.
		FHittestGrid* RootHittestGrid = InvalidationRoot->GetHittestGrid();

		// Under a nested root the target is in the grid that the nested root appends, so only a hit test tells whether a click reaches it.
		FVector2f TargetPosition = FVector2f::ZeroVector;
		auto IsTargetHittestable = [&TargetWidget, &NestedPanel, &TargetPosition, RootHittestGrid]()
		{
			if (!NestedPanel)
			{
				return RootHittestGrid->ContainsWidget(&TargetWidget.Get());
			}

			const TArray<FWidgetAndPointer> BubblePath = RootHittestGrid->GetBubblePath(TargetPosition, 0.0f, false);
			return BubblePath.ContainsByPredicate(
				[&TargetWidget](const FWidgetAndPointer& PathWidget)
				{
					return PathWidget.Widget == TargetWidget;
				});
		};

		// The first paints run on the slow path. Paint until the root settles on the fast path, the only path that keeps the grid between frames.
		const int32 MaxSettlePaints = 4;
		for (int32 PaintIndex = 0; PaintIndex < MaxSettlePaints; ++PaintIndex)
		{
			ProcessInvalidationAndPrepass();
			Paint();
			if (InvalidationRoot->GetLastPaintType() == ESlateInvalidationPaintType::Fast)
			{
				break;
			}
		}

		if (InvalidationRoot->GetLastPaintType() != ESlateInvalidationPaintType::Fast)
		{
			Test.AddError(FString::Printf(TEXT("%s: the invalidation root never settled on the fast path."), *CaseName));
			return;
		}

		TargetPosition = TargetWidget->GetPaintSpaceGeometry().GetAbsolutePositionAtCoordinates(FVector2f(0.5f, 0.5f));

		const bool bNestedPanelInGridBeforeChange = !NestedPanel || RootHittestGrid->ContainsWidget(NestedPanel.Get());
		if (!RootHittestGrid->ContainsWidget(ChangedWidget.Get()) || !bNestedPanelInGridBeforeChange || !IsTargetHittestable())
		{
			Test.AddError(FString::Printf(TEXT("%s: the changed widget and the target have to be hit-testable before the visibility changes."), *CaseName));
			return;
		}

		// Change the visibility and the hierarchy in the same frame.
		if (Case.VisibilitySource == EVisibilitySource::BoundAttribute)
		{
			*BoundVisibility = Case.NewVisibility;
		}
		else
		{
			ChangedWidget->SetVisibility(Case.NewVisibility);
		}

		if (Case.HierarchyChange != EHierarchyChange::None)
		{
			TSharedRef<SVerticalBox> ChangedHierarchyWidget = Case.HierarchyChange == EHierarchyChange::DirectParent ? DirectParentWidget : GrandParentWidget;
			ChangedHierarchyWidget->AddSlot()
			.AutoHeight()
			[
				SNew(SSpacer)
				.Size(FVector2D(10.0, 10.0))
			];
		}

		ProcessInvalidationAndPrepass();

		const bool bHierarchyChanged = Case.HierarchyChange != EHierarchyChange::None;

		// A hierarchy change that is processed after a paint is not followed by another paint in that frame,
		// so a widget that stays hit-testable must not depend on a paint to be put back in the grid.
		if (Case.NewVisibility == EVisibility::Visible)
		{
			Test.AddErrorIfFalse(RootHittestGrid->ContainsWidget(ChangedWidget.Get()),
				FString::Printf(TEXT("%s: the changed widget has to stay in the hittest grid until the paint."), *CaseName));
		}
		// Without a hierarchy change the Visibility invalidation takes the whole subtree out of the grid and the paint puts it back.
		if (Case.NewVisibility == EVisibility::Visible || (Case.NewVisibility == EVisibility::SelfHitTestInvisible && bHierarchyChanged))
		{
			Test.AddErrorIfFalse(IsTargetHittestable(),
				FString::Printf(TEXT("%s: the target has to stay hit-testable until the paint."), *CaseName));
		}

		Paint();

		// A slow paint repaints every widget, so the test would pass without testing anything.
		if (InvalidationRoot->GetLastPaintType() != ESlateInvalidationPaintType::Fast)
		{
			Test.AddError(FString::Printf(TEXT("%s: the invalidation root did not take the fast path."), *CaseName));
			return;
		}

		// Known gap: a nested root that only stops being hit-testable itself keeps its entry,
		// because removing the entry would also detach the grid its children are hit-tested through.
		const bool bNestedRootKeepsOwnEntry = Case.NestedRoot == ENestedRoot::ChangedWidget && Case.NewVisibility == EVisibility::SelfHitTestInvisible && bHierarchyChanged;

		const bool bExpectChangedWidgetInGrid = Case.NewVisibility.IsHitTestVisible() || bNestedRootKeepsOwnEntry;
		const bool bExpectTargetHittestable = Case.NewVisibility.IsVisible() && Case.NewVisibility.AreChildrenHitTestVisible();

		const bool bChangedWidgetInGrid = RootHittestGrid->ContainsWidget(ChangedWidget.Get());
		const bool bTargetHittestable = IsTargetHittestable();

		Test.AddErrorIfFalse(bChangedWidgetInGrid == bExpectChangedWidgetInGrid,
			FString::Printf(TEXT("%s: the changed widget is %s the hittest grid."),
				*CaseName,
				bChangedWidgetInGrid ? TEXT("still in") : TEXT("missing from")));

		Test.AddErrorIfFalse(bTargetHittestable == bExpectTargetHittestable,
			FString::Printf(TEXT("%s: the target %s."),
				*CaseName,
				bTargetHittestable ? TEXT("can still be hit") : TEXT("cannot be hit anymore")));

		if (Case.NestedRoot == ENestedRoot::ChildOfChangedWidget)
		{
			// The nested root keeps its own visibility, so it follows what the changed widget lets its children do.
			const bool bNestedPanelInGrid = RootHittestGrid->ContainsWidget(NestedPanel.Get());
			Test.AddErrorIfFalse(bNestedPanelInGrid == bExpectTargetHittestable,
				FString::Printf(TEXT("%s: the nested root is %s the hittest grid."),
					*CaseName,
					bNestedPanelInGrid ? TEXT("still in") : TEXT("missing from")));
		}
	}
}

bool FSlateHittestGridVisibilityWithChildOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Slate::Test::HittestGridVisibilityWithChildOrder;

	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("Skipped: requires an initialized Slate application."));
		return true;
	}

	// Under global invalidation SInvalidationPanel::GetCanCache() is false, so the panel never becomes its own invalidation root.
	// The window cases turn global invalidation on themselves, so they run either way.
	TArray<EInvalidationRoot, TInlineAllocator<2>> InvalidationRoots;
	InvalidationRoots.Add(EInvalidationRoot::Window);
	if (GSlateEnableGlobalInvalidation)
	{
		AddInfo(TEXT("The invalidation panel cases are skipped: they require Slate.EnableGlobalInvalidation to be off."));
	}
	else
	{
		InvalidationRoots.Add(EInvalidationRoot::InvalidationPanel);
	}

	// Visible is the control for the hierarchy change: nothing may be dropped from the grid when the visibility stays the same.
	const EVisibility Visibilities[] =
	{
		EVisibility::Visible,
		EVisibility::Collapsed,
		EVisibility::Hidden,
		EVisibility::HitTestInvisible,
		EVisibility::SelfHitTestInvisible,
	};
	const EVisibilitySource VisibilitySources[] = { EVisibilitySource::SetVisibility, EVisibilitySource::BoundAttribute };
	const EHierarchyChange HierarchyChanges[] = { EHierarchyChange::None, EHierarchyChange::DirectParent, EHierarchyChange::GrandParent };

	// A nested invalidation panel is only a root while global invalidation is off, which the window cases turn on.
	const ENestedRoot NoNestedRoot[] = { ENestedRoot::None };
	const ENestedRoot AllNestedRoots[] = { ENestedRoot::None, ENestedRoot::ChildOfChangedWidget, ENestedRoot::ChangedWidget };

	for (EInvalidationRoot InvalidationRoot : InvalidationRoots)
	{
		const TConstArrayView<ENestedRoot> NestedRoots = InvalidationRoot == EInvalidationRoot::Window ? MakeConstArrayView(NoNestedRoot) : MakeConstArrayView(AllNestedRoots);
		for (ENestedRoot NestedRoot : NestedRoots)
		{
			for (EHierarchyChange HierarchyChange : HierarchyChanges)
			{
				for (EVisibilitySource VisibilitySource : VisibilitySources)
				{
					for (const EVisibility& NewVisibility : Visibilities)
					{
						RunCase(*this, FTestCase{ InvalidationRoot, NewVisibility, VisibilitySource, HierarchyChange, NestedRoot });
					}
				}
			}
		}
	}

	return true;
}

#endif //WITH_AUTOMATION_WORKER && WITH_SLATE_DEBUGGING
