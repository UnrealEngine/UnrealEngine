// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Set.h"
#include "CQTest.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/Visibility.h"
#include "Shared/WFTestScope.h"
#include "WFQueryTermTypes.h"
#include "WFSubsystem.h"
#include "WFWaitAsyncResult.h"
#include "Widgets/SWFTestPanel.h"

namespace UE::WidgetFinderTests::LiveState
{
	/**
	 * State changes that send no invalidation. SWidget registers EnabledState with EInvalidateWidgetReason::None,
	 * so the store has to notice SetEnabled from the paint hook, or from the reconcile sweep when nothing paints.
	 * Hovered is registered the same way. Driven on the panel's bare leaf, since several stock widgets override
	 * those reasons and invalidate.
	 */
	TEST_CLASS_WITH_FLAGS(WidgetFinderLiveState, "Editor.WidgetFinder.LiveState", WidgetFinderTestFlags)
	{
		FTestScope Scope;

		BEFORE_EACH() { Scope.Setup(); }
		AFTER_EACH() { Scope.TearDown(); }

		static int32 LeafCount(const TCHAR* EnabledValue)
		{
			return RunQuery(Scoped(*FString::Printf(TEXT("and(tag(WFTestLeaf), enabled(%s))"), EnabledValue))).TotalMatchCount;
		}

		static int32 HoveredLeafCount(const TCHAR* HoveredValue)
		{
			return RunQuery(Scoped(*FString::Printf(TEXT("and(tag(WFTestLeaf), hovered(%s))"), HoveredValue))).TotalMatchCount;
		}

		/**
		 * Moves the mouse to the centre of the rect the finder reports for Tag, through Slate's hit testing as a real
		 * mouse is, so the widget there gets OnMouseEnter and the one it left OnMouseLeave. False when Tag is not stored.
		 */
		static bool MoveMouseOver(const TCHAR* Tag)
		{
			const FWidgetFinderQueryResponse Response = RunQuery(Scoped(*FString::Printf(TEXT("tag(%s)"), Tag)));
			if (Response.Results.Num() != 1)
			{
				return false;
			}
			const FWidgetFinderQueryMatch& Match = Response.Results[0];
			const FVector2f Center(
				FieldFloat(Match, TEXT("x")) + FieldFloat(Match, TEXT("abswidth")) * 0.5f,
				FieldFloat(Match, TEXT("y")) + FieldFloat(Match, TEXT("absheight")) * 0.5f);

			// The OS cursor moves too: each Slate tick synthesizes a move at the real cursor position, which would
			// otherwise send the leaf OnMouseLeave before the cache flushes.
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.SetCursorPos(FVector2D(Center));
			const FPointerEvent Move(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex,
				Center, Center, TSet<FKey>(), FKey(), 0.0f, FModifierKeysState());
			Slate.ProcessMouseMoveEvent(Move);
			return true;
		}

		TEST_METHOD(SetEnabled_ReachesTheStoreBothWays)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored() && LeafCount(TEXT("true")) == 1; })
				.Then([this]() { Scope.Panel->SetLeafEnabled(false); })
				.Until(TEXT("The disabled leaf is stored as disabled"), []()
				{
					TickSlate();
					return LeafCount(TEXT("false")) == 1;
				})
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(0, LeafCount(TEXT("true")), TEXT("enabled(true) no longer matches it")));
					Scope.Panel->SetLeafEnabled(true);
				})
				.Until(TEXT("The re-enabled leaf is stored as enabled"), []()
				{
					TickSlate();
					return LeafCount(TEXT("true")) == 1;
				});
		}

		TEST_METHOD(SetEnabled_ResolvesAWaitForTheDisabledState)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored() && LeafCount(TEXT("true")) == 1; })
				.Then([this]()
				{
					const UWidgetFinderWaitAsyncResult* Result = Scope.StartWait(
						Scoped(TEXT("and(tag(WFTestLeaf), enabled(false))")),
						EWidgetFinderQueryComparisonOperator::GreaterOrEqual, 1, 5.0);
					ASSERT_THAT(IsTrue(!Result->bIsComplete, TEXT("The leaf starts enabled")));

					Scope.Panel->SetLeafEnabled(false);
				})
				.Until([this]()
				{
					TickSlate();
					return Scope.WaitResult->bIsComplete;
				})
				.Then([this]()
				{
					ASSERT_THAT(IsTrue(WaitFlag(*Scope.WaitResult, TEXT("bConditionMet")),
						TEXT("The wait resolved on the disabled state")));
					ASSERT_THAT(IsTrue(!WaitFlag(*Scope.WaitResult, TEXT("bTimedOut")),
						TEXT("Not on the timeout")));
				});
		}

		TEST_METHOD(SetEnabled_ReachesTheStoreWhileNotPainting)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored() && LeafCount(TEXT("true")) == 1; })
				// The visibility change invalidates, so the row is re-extracted as hidden before the leaf is disabled.
				.Then([this]() { Scope.Panel->SetLeafVisibility(EVisibility::Hidden); })
				.Until([]()
				{
					TickSlate();
					return RunQuery(Scoped(TEXT("and(tag(WFTestLeaf), visible(false))"))).TotalMatchCount == 1;
				})
				.Then([this]() { Scope.Panel->SetLeafEnabled(false); })
				.Until(TEXT("The reconcile sweep stores the hidden leaf as disabled"), []()
				{
					TickSlate();
					return LeafCount(TEXT("false")) == 1;
				});
		}

		TEST_METHOD(Hovered_ReachesTheStoreBothWays)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored() && HoveredLeafCount(TEXT("false")) == 1; })
				.Then([this]() { ASSERT_THAT(IsTrue(MoveMouseOver(TEXT("WFTestLeaf")), TEXT("The leaf is stored"))); })
				.Until(TEXT("The hovered leaf is stored as hovered"), []()
				{
					TickSlate();
					return HoveredLeafCount(TEXT("true")) == 1;
				})
				// The label is another child of the same box, so the mouse leaves the leaf without leaving the window.
				.Then([this]() { ASSERT_THAT(IsTrue(MoveMouseOver(TEXT("WFTestLabel")), TEXT("The label is stored"))); })
				.Until(TEXT("The leaf is stored as no longer hovered"), []()
				{
					TickSlate();
					return HoveredLeafCount(TEXT("false")) == 1;
				});
		}
	};
}
