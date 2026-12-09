// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "Shared/WFTestScope.h"
#include "WFSubsystem.h"
#include "Widgets/SWFTestPanel.h"

namespace UE::WidgetFinderTests::StoreService
{
	TEST_CLASS_WITH_FLAGS(WidgetFinderStoreService, "Editor.WidgetFinder.StoreService", WidgetFinderTestFlags)
	{
		FTestScope Scope;

		BEFORE_EACH() { Scope.Setup(); }
		AFTER_EACH() { Scope.TearDown(); }

		TEST_METHOD(Start_ReportsRunningBackendAndWidgets)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			// Setup already started it, so stop first to exercise a cold start rather than a repeat one.
			Finder().StopService();

			const FWidgetFinderServiceResponse Response = Finder().StartService();
			ASSERT_THAT(IsTrue(Response.bRunning, TEXT("Service runs after a start")));
			ASSERT_THAT(IsTrue(!Response.Backend.IsEmpty(), TEXT("A backend was opened")));

			// The primed backlog is written by the budgeted flushes over the next frames, not by Start itself.
			TestCommandBuilder
				.Until(TEXT("Starting primes from the live tree"), []()
				{
					TickSlate();
					return Finder().GetServiceStatus().WidgetCount > 0;
				});
		}

		TEST_METHOD(Start_IsIdempotent)
		{
			const FWidgetFinderServiceResponse First = Finder().StartService();
			const FWidgetFinderServiceResponse Second = Finder().StartService();

			ASSERT_THAT(IsTrue(Second.bRunning, TEXT("A second start leaves the service running")));
			ASSERT_THAT(AreEqual(First.Backend, Second.Backend, TEXT("Backend is unchanged")));
		}

		TEST_METHOD(Status_MatchesTheRunningService)
		{
			const FWidgetFinderServiceResponse Started = Finder().StartService();
			const FWidgetFinderServiceResponse Status = Finder().GetServiceStatus();

			ASSERT_THAT(IsTrue(Status.bRunning, TEXT("Status agrees the service runs")));
			ASSERT_THAT(AreEqual(Started.Backend, Status.Backend, TEXT("Status reports the same backend")));
		}

		TEST_METHOD(Status_DoesNotStartTheService)
		{
			Finder().StopService();

			const FWidgetFinderServiceResponse Response = Finder().GetServiceStatus();
			ASSERT_THAT(IsTrue(!Response.bRunning, TEXT("Reading status starts nothing")));
		}

		TEST_METHOD(Stop_ClearsBackendAndCount)
		{
			const FWidgetFinderServiceResponse Response = Finder().StopService();
			ASSERT_THAT(IsTrue(!Response.bRunning, TEXT("Service is stopped")));
			ASSERT_THAT(IsTrue(Response.Backend.IsEmpty(), TEXT("No backend while stopped")));
			ASSERT_THAT(AreEqual(0, Response.WidgetCount, TEXT("Stopping empties the store")));
		}

		TEST_METHOD(Stop_IsIdempotent)
		{
			Finder().StopService();

			const FWidgetFinderServiceResponse Response = Finder().StopService();
			ASSERT_THAT(IsTrue(!Response.bRunning, TEXT("A second stop is harmless")));
		}

		TEST_METHOD(IgnoreTag_HidesAndRestoresThePanelSubtree)
		{
			if (SkipWithoutPainting(*TestRunner))
			{
				return;
			}

			TestCommandBuilder
				.StartWhen([]() { return IsPanelStored(); })
				.Then([this]()
				{
					// FCache::IsIgnored runs at ingest, so only a restart reconsiders an already-stored widget.
					Scope.Panel->SetIgnoredByFinder(true);
					RestartService();
				})
				// The window arriving proves the re-prime landed, an empty store would also pass the panel check.
				.Until([]() { return IsWindowStored() && !IsPanelStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(0, RunQuery(Scoped(TEXT("tag(WFTestLabel)"))).TotalMatchCount,
						TEXT("The whole subtree went, not just the tagged panel")));

					Scope.Panel->SetIgnoredByFinder(false);
					RestartService();
				})
				.Until([]() { return IsPanelStored(); })
				.Then([this]()
				{
					ASSERT_THAT(AreEqual(1, RunQuery(Scoped(TEXT("tag(WFTestLabel)"))).TotalMatchCount,
						TEXT("Untagging brings the whole subtree back")));
				});
		}
	};
}
