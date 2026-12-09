// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "CQTest.h"
#include "Shared/WFTestScope.h"
#include "WFSubsystem.h"

namespace UE::WidgetFinderTests::Highlight
{
	/**
	 * The overlay is unobservable: FHighlighter draws the border into the window's draw-element list and
	 * creates no widget, so nothing of it reaches the store. These tests assert the call's own report and
	 * cross-check it against Query on the same string.
	 */
	TEST_CLASS_WITH_FLAGS(WidgetFinderHighlight, "Editor.WidgetFinder.Highlight", WidgetFinderTestFlags)
	{
		FTestScope Scope;

		BEFORE_EACH() { Scope.Setup(); }
		AFTER_EACH() { Scope.TearDown(); }

		TEST_METHOD(ReportsWhatItOutlined)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					const FWidgetFinderHighlightResponse Response =
						RunHighlight(Scoped(TEXT("tag(WFTestButton)")));
					ASSERT_THAT(IsTrue(Response.bSuccess, TEXT("Highlight ran")));
					ASSERT_THAT(AreEqual(1, Response.TotalMatchCount,
						TEXT("The tagged button was outlined")));
				});
		}

		TEST_METHOD(CountAgreesWithQuery)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					const FString Query = Scoped(TEXT("type(*)"));
					ASSERT_THAT(AreEqual(RunQuery(Query).TotalMatchCount, RunHighlight(Query).TotalMatchCount,
						TEXT("Both tools count the same match set")));
				});
		}

		TEST_METHOD(EmptyQueryClears)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					RunHighlight(Scoped(TEXT("tag(WFTestButton)")));

					const FWidgetFinderHighlightResponse Response = RunHighlight(FString());
					ASSERT_THAT(IsTrue(Response.bSuccess, TEXT("An empty query is a clear, not a failure")));
					ASSERT_THAT(AreEqual(0, Response.TotalMatchCount, TEXT("Nothing is outlined")));
				});
		}

		TEST_METHOD(MalformedQueryFails)
		{
			const FWidgetFinderHighlightResponse Response = RunHighlight(TEXT("visibl(true)"));
			ASSERT_THAT(IsTrue(!Response.bSuccess, TEXT("A bad query cannot be highlighted")));
			ASSERT_THAT(IsTrue(!Response.ErrorMessage.IsEmpty(), TEXT("The reason is reported")));
		}

		TEST_METHOD(FailsWhileTheServiceIsStopped)
		{
			Finder().StopService();

			const FWidgetFinderHighlightResponse Response = RunHighlight(Scoped(TEXT("tag(WFTestButton)")));
			ASSERT_THAT(IsTrue(!Response.bSuccess, TEXT("Nothing is mirrored to highlight")));
			ASSERT_THAT(IsTrue(!Response.ErrorMessage.IsEmpty(), TEXT("The reason is reported")));
		}

		TEST_METHOD(ClearLeavesTheToolsUsable)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					RunHighlight(Scoped(TEXT("tag(WFTestButton)")));
					Finder().ClearHighlight();

					const FWidgetFinderHighlightResponse Response =
						RunHighlight(Scoped(TEXT("tag(WFTestButton)")));
					ASSERT_THAT(IsTrue(Response.bSuccess,
						TEXT("Highlighting again after a clear still works")));
					ASSERT_THAT(AreEqual(1, Response.TotalMatchCount, TEXT("And still matches")));
				});
		}

		TEST_METHOD(ClearWithNothingShowingIsHarmless)
		{
			Finder().ClearHighlight();
			Finder().ClearHighlight();

			ASSERT_THAT(IsTrue(Finder().GetServiceStatus().bRunning,
				TEXT("Clearing nothing disturbs nothing")));
		}
	};
}
