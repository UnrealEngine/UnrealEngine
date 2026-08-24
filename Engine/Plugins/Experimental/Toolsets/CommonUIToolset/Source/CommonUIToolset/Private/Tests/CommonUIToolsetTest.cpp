// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#include "CommonActivatableWidget.h"
#include "CommonUIEventLogger.h"
#include "CommonUIQuery.h"
#include "CommonUISymbolication.h"
#include "CommonUIToolset.h"
#include "CommonUIToolsetTypes.h"
#include "CommonUITreeVisualizer.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SBox.h"

namespace CommonUIToolsetTest
{
	const auto Flags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;
}

BEGIN_DEFINE_SPEC(FCommonUIToolsetSpec, "AIAssistant.Toolsets.CommonUIToolset", CommonUIToolsetTest::Flags)

	// Fixture widgets are reachable only from here, so without a strong reference a GC between
	// creating one and asserting on it would collect it.
	TArray<TStrongObjectPtr<UCommonActivatableWidget>> Widgets;

	// Set only for the tests that need the event logger's world filter to accept their fixtures.
	UWorld* FixtureWorld = nullptr;

	/**
	 * A bare activatable widget the event logger accepts as belonging to the inspected world.
	 *
	 * The event logger ignores widgets whose GetWorld() differs from the resolved PIE world.
	 * UCommonUserWidget::GetWorld() falls back to GWorld - the editor world - when the outer chain
	 * yields nothing, so a widget outered to the transient package reports the wrong world rather
	 * than none, and is filtered out. Outering to the fixture world when there is one is what makes
	 * the widget visible to the event logger.
	 */
	UCommonActivatableWidget* MakeWidget(const FString& Name)
	{
		UObject* Outer = FixtureWorld ? (UObject*)FixtureWorld : GetTransientPackage();
		UCommonActivatableWidget* Widget = NewObject<UCommonActivatableWidget>(Outer, FName(*Name));
		Widgets.Add(TStrongObjectPtr<UCommonActivatableWidget>(Widget));
		return Widget;
	}

	/**
	 * Stands up a PIE-typed world that CommonUIQuery::ResolvePIEWorld finds, so the event logger's
	 * world filter can be exercised without launching an actual PIE session.
	 *
	 * Registered with the engine (rather than a bare UWorld::CreateWorld) because resolution walks
	 * GEngine's world contexts looking for the PIE one. The world does not tick and has no game
	 * instance; the event logger tolerates that, and none of these tests need players or routers.
	 */
	void CreateFixtureWorld()
	{
		FixtureWorld = UWorld::CreateWorld(EWorldType::PIE, /*bInformEngineOfWorld=*/false, FName(*UniqueName(TEXT("CommonUIToolsetFixtureWorld"))));
		FixtureWorld->SetShouldTick(false);
		GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(FixtureWorld);
	}

	void DestroyFixtureWorld()
	{
		if (!FixtureWorld)
		{
			return;
		}

		GEngine->DestroyWorldContext(FixtureWorld);
		FixtureWorld->DestroyWorld(/*bBroadcastWorldDestroyedEvent=*/false);
		FixtureWorld = nullptr;
	}

	// The event logger and the widget iterator see every activatable widget alive in the editor, so
	// assertions have to address this test's own widgets by a name nothing else can collide with.
	static FString UniqueName(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

	// Runs Body within a scope where UKismetSystemLibrary::RaiseScriptError is captured, and returns
	// the raised message (empty if none).
	FString CaptureError(TFunction<void()> Body)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Body));
		return ExceptionHandler.GetException();
	}

	// The no-session error paths cannot be asserted while a session is running.
	static bool IsPIERunning()
	{
		return CommonUIQuery::ResolvePIEGameInstance() != nullptr;
	}

	static const FCommonUIEvent* FindEvent(const TArray<FCommonUIEvent>& Events, const FString& WidgetName, ECommonUIToolsetEventType Type)
	{
		return Events.FindByPredicate([&WidgetName, Type](const FCommonUIEvent& Event)
		{
			return Event.EventType == Type && Event.WidgetName == WidgetName;
		});
	}

	static const FCommonUIOverlayEntry* FindEntry(const TArray<FCommonUIOverlayEntry>& Entries, const UWidget* Widget)
	{
		return Entries.FindByPredicate([Widget](const FCommonUIOverlayEntry& Entry)
		{
			return Entry.UMGWidget.Get() == Widget;
		});
	}

	/**
	 * A dump exercising every shape the grammar has: an active root, a second root with no header
	 * separating it, nested levels, binding lines sharing their owner's indentation, and a node that
	 * opts out of activation focus with no cached Slate widget.
	 */
	static FString MakeTwoRootDump()
	{
		return
			TEXT("** Active Root **\n")
			TEXT("RootMenu: IsActivated? [true]. LayerId=[1400]. [0] Normal Bindings. SupportsActivationFocus [true]\n")
			TEXT("    Screen: IsActivated? [true]. LayerId=[1401]. [2] Normal Bindings. SupportsActivationFocus [true]\n")
			TEXT("    -Back: Owner [Screen], Mode [Menu], Displayed? [true], UserIndex [0]\n")
			TEXT("    -Confirm: Owner [Screen], Mode [Menu], Displayed? [false], UserIndex [0]\n")
			TEXT("        Tab: IsActivated? [false]. LayerId=[1402]. [0] Normal Bindings. SupportsActivationFocus [true]\n")
			TEXT("*****************\n")
			TEXT("OtherRoot: IsActivated? [true]. LayerId=[900]. [0] Normal Bindings. SupportsActivationFocus [true]\n")
			TEXT("    OtherChild: IsActivated? [true]. LayerId=[901]. [0] Normal Bindings. SupportsActivationFocus [true]\n")
			TEXT("    Passthrough: IsActivated? [false]. LayerId=[-1]. [0] Normal Bindings. SupportsActivationFocus [false]");
	}

	/** A tree wide and deep enough that a naive placement would overlap somewhere. */
	static FString MakeWideDump()
	{
		FString Dump = TEXT("** Active Root **\nWideRoot: IsActivated? [true]. LayerId=[0]. [0] Normal Bindings. SupportsActivationFocus [true]\n");
		for (int32 BranchIndex = 0; BranchIndex < 5; ++BranchIndex)
		{
			Dump += FString::Printf(
				TEXT("    Branch%d: IsActivated? [true]. LayerId=[%d]. [0] Normal Bindings. SupportsActivationFocus [true]\n"),
				BranchIndex, 100 + BranchIndex);

			// Uneven child counts are what make lopsided subtrees, which is where a parent centred on
			// the wrong point starts colliding with its neighbour.
			for (int32 LeafIndex = 0; LeafIndex <= BranchIndex; ++LeafIndex)
			{
				Dump += FString::Printf(
					TEXT("        Leaf%d_%d: IsActivated? [false]. LayerId=[-1]. [0] Normal Bindings. SupportsActivationFocus [true]\n"),
					BranchIndex, LeafIndex);
			}
		}
		return Dump;
	}

END_DEFINE_SPEC(FCommonUIToolsetSpec)

void FCommonUIToolsetSpec::Define()
{
	AfterEach([this]()
	{
		FCommonUIEventLogger::Get().Stop();
		FCommonUIEventLogger::Get().Clear();
		// The widgets are outered to the fixture world, so they go first.
		Widgets.Reset();
		DestroyFixtureWorld();
	});

	Describe(TEXT("UCommonActivatableWidget::OnAnyActivationChanged"), [this]()
	{
		It(TEXT("broadcasts once per committed state change"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("PatchWidget")));

			TArray<bool> Broadcasts;
			const FDelegateHandle Handle = UCommonActivatableWidget::OnAnyActivationChanged.AddLambda(
				[&Broadcasts, Widget](UCommonActivatableWidget& Changed, bool bIsActivated)
				{
					if (&Changed == Widget)
					{
						Broadcasts.Add(bIsActivated);
					}
				});

			Widget->ActivateWidget();
			Widget->ActivateWidget(); // already active: ActivateWidget's guard suppresses a second broadcast
			Widget->DeactivateWidget();
			UCommonActivatableWidget::OnAnyActivationChanged.Remove(Handle);

			if (TestEqual(TEXT("One broadcast per transition"), Broadcasts.Num(), 2))
			{
				TestTrue(TEXT("First broadcast reports activation"), Broadcasts[0]);
				TestFalse(TEXT("Second broadcast reports deactivation"), Broadcasts[1]);
			}
		});

		It(TEXT("reports the widget as already active when it broadcasts activation"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("StateAtBroadcast")));

			bool bWasActiveAtBroadcast = false;
			const FDelegateHandle Handle = UCommonActivatableWidget::OnAnyActivationChanged.AddLambda(
				[&bWasActiveAtBroadcast, Widget](UCommonActivatableWidget& Changed, bool bIsActivated)
				{
					if (&Changed == Widget && bIsActivated)
					{
						bWasActiveAtBroadcast = Changed.IsActivated();
					}
				});

			Widget->ActivateWidget();
			UCommonActivatableWidget::OnAnyActivationChanged.Remove(Handle);

			TestTrue(TEXT("IsActivated() is already true when the delegate fires"), bWasActiveAtBroadcast);
		});
	});

	Describe(TEXT("EventLogger"), [this]()
	{
		// The event logger only logs widgets belonging to the resolved PIE world, so these tests need
		// one to exist and to own their fixtures.
		BeforeEach([this]()
		{
			CreateFixtureWorld();
		});

		It(TEXT("logs activation and deactivation with the widget name and class"), [this]()
		{
			const FString Name = UniqueName(TEXT("LoggedWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			UCommonUIToolset::StartEventLogging();
			Widget->ActivateWidget();
			Widget->DeactivateWidget();
			UCommonUIToolset::StopEventLogging();

			TArray<FCommonUIEvent> Events;
			FCommonUIEventLogger::Get().GetEventsOldestFirst(Events);

			const FCommonUIEvent* Activated = FindEvent(Events, Name, ECommonUIToolsetEventType::Activated);
			const FCommonUIEvent* Deactivated = FindEvent(Events, Name, ECommonUIToolsetEventType::Deactivated);
			if (TestNotNull(TEXT("Activation logged"), Activated) && TestNotNull(TEXT("Deactivation logged"), Deactivated))
			{
				TestEqual(TEXT("Widget class logged"), Activated->WidgetClass, UCommonActivatableWidget::StaticClass()->GetName());
				TestTrue(TEXT("Activation precedes deactivation"), Activated->Seq < Deactivated->Seq);
				TestEqual(TEXT("No callstack captured by default"), Activated->CallstackAddrs.Num(), 0);
			}
		});

		It(TEXT("ignores events broadcast while not logging"), [this]()
		{
			const FString Name = UniqueName(TEXT("UnloggedWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			Widget->ActivateWidget();

			TArray<FCommonUIEvent> Events;
			FCommonUIEventLogger::Get().GetEventsOldestFirst(Events);
			TestNull(TEXT("Nothing logged before Start"), FindEvent(Events, Name, ECommonUIToolsetEventType::Activated));
		});

		It(TEXT("logs widget rebuilds"), [this]()
		{
			const FString Name = UniqueName(TEXT("RebuiltWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			UCommonUIToolset::StartEventLogging();
			UCommonActivatableWidget::OnRebuilding.Broadcast(*Widget);
			UCommonUIToolset::StopEventLogging();

			TArray<FCommonUIEvent> Events;
			FCommonUIEventLogger::Get().GetEventsOldestFirst(Events);
			TestNotNull(TEXT("Rebuild logged"), FindEvent(Events, Name, ECommonUIToolsetEventType::WidgetRebuilt));
		});

		It(TEXT("captures raw callstack addresses and defers symbolication to query time"), [this]()
		{
			const FString Name = UniqueName(TEXT("CallstackWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			UCommonUIToolset::StartEventLogging(/*bCaptureCallstacks=*/true);
			Widget->ActivateWidget();
			UCommonUIToolset::StopEventLogging();

			TArray<FCommonUIEvent> Events;
			FCommonUIEventLogger::Get().GetEventsOldestFirst(Events);
			const FCommonUIEvent* Logged = FindEvent(Events, Name, ECommonUIToolsetEventType::Activated);
			if (TestNotNull(TEXT("Activation logged"), Logged))
			{
				TestTrue(TEXT("Callstack addresses captured"), Logged->CallstackAddrs.Num() > 0);
				TestEqual(TEXT("Names not resolved at capture time"), Logged->Callstack.Num(), 0);

				FCommonUIEvent Symbolicated = *Logged;
				CommonUISymbolication::SymbolicateInPlace(Symbolicated);
				TestTrue(TEXT("Symbolication resolves frame names"), Symbolicated.Callstack.Num() > 0);
			}

			const TArray<FCommonUIEvent> Queried =
				UCommonUIToolset::GetLoggedEvents(Name, TEXT(""), -1, 50, /*bIncludeCallstacks=*/true);
			if (TestEqual(TEXT("One event matches the widget name"), Queried.Num(), 1))
			{
				TestTrue(TEXT("Query symbolicates when asked"), Queried[0].Callstack.Num() > 0);
			}

			const TArray<FCommonUIEvent> WithoutCallstacks =
				UCommonUIToolset::GetLoggedEvents(Name, TEXT(""), -1, 50, /*bIncludeCallstacks=*/false);
			if (TestEqual(TEXT("One event matches the widget name"), WithoutCallstacks.Num(), 1))
			{
				TestEqual(TEXT("Query omits callstacks when not asked"), WithoutCallstacks[0].Callstack.Num(), 0);
			}
		});

		It(TEXT("reports status and clears the buffer on restart"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("StatusWidget")));

			UCommonUIToolset::StartEventLogging();
			Widget->ActivateWidget();

			const FCommonUIEventLoggerStatus Status = UCommonUIToolset::GetEventLoggingStatus();
			TestTrue(TEXT("Status reports logging"), Status.bLogging);
			TestTrue(TEXT("Status counts the event"), Status.EventCount > 0);
			TestTrue(TEXT("Status reports a time span"), Status.LastTimeSeconds >= Status.FirstTimeSeconds);
			TestEqual(TEXT("Nothing dropped"), Status.DroppedCount, 0);

			UCommonUIToolset::StartEventLogging();
			TestEqual(TEXT("Restart clears the buffer"), UCommonUIToolset::GetEventLoggingStatus().EventCount, 0);

			UCommonUIToolset::StopEventLogging();
			const FCommonUIEventLoggerStatus Stopped = UCommonUIToolset::GetEventLoggingStatus();
			TestFalse(TEXT("Status reports stopped"), Stopped.bLogging);
			TestEqual(TEXT("Stop unsubscribes the players"), Stopped.SubscribedPlayerCount, 0);
		});

		It(TEXT("raises for a non-positive buffer size"), [this]()
		{
			const FString Error = CaptureError([]()
			{
				UCommonUIToolset::StartEventLogging(/*bCaptureCallstacks=*/false, /*BufferSize=*/0);
			});
			TestTrue(TEXT("Non-positive buffer size raises"), Error.Contains(TEXT("BufferSize must be at least 1")));
			TestFalse(TEXT("Logging did not start"), UCommonUIToolset::GetEventLoggingStatus().bLogging);
		});
	});

	Describe(TEXT("Event queries"), [this]()
	{
		// These drive real activations to populate the buffer, so they need the same world the
		// event logger filters on.
		BeforeEach([this]()
		{
			CreateFixtureWorld();
		});

		It(TEXT("filters by widget name, event type and count"), [this]()
		{
			const FString Kept = UniqueName(TEXT("KeptWidget"));
			const FString Other = UniqueName(TEXT("OtherWidget"));
			UCommonActivatableWidget* KeptWidget = MakeWidget(Kept);
			UCommonActivatableWidget* OtherWidget = MakeWidget(Other);

			UCommonUIToolset::StartEventLogging();
			KeptWidget->ActivateWidget();
			KeptWidget->DeactivateWidget();
			OtherWidget->ActivateWidget();
			UCommonUIToolset::StopEventLogging();

			const TArray<FCommonUIEvent> ByName = UCommonUIToolset::GetLoggedEvents(Kept);
			TestEqual(TEXT("Name filter keeps only that widget's events"), ByName.Num(), 2);

			const TArray<FCommonUIEvent> ByType = UCommonUIToolset::GetLoggedEvents(Kept, TEXT("Activated"));
			if (TestEqual(TEXT("Type filter keeps one event"), ByType.Num(), 1))
			{
				TestEqual(TEXT("Type filter keeps the activation"), ByType[0].EventType, ECommonUIToolsetEventType::Activated);
			}

			const TArray<FCommonUIEvent> Capped = UCommonUIToolset::GetLoggedEvents(Kept, TEXT(""), -1, 1);
			if (TestEqual(TEXT("MaxCount caps the result"), Capped.Num(), 1))
			{
				TestEqual(TEXT("The newest event is kept"), Capped[0].EventType, ECommonUIToolsetEventType::Deactivated);
			}
		});

		It(TEXT("returns the timeline oldest-first"), [this]()
		{
			const FString Name = UniqueName(TEXT("TimelineWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			UCommonUIToolset::StartEventLogging();
			Widget->ActivateWidget();
			Widget->DeactivateWidget();
			UCommonUIToolset::StopEventLogging();

			TArray<FCommonUIEvent> Entries = UCommonUIToolset::GetEventTimeline();
			Entries.RemoveAll([&Name](const FCommonUIEvent& Entry) { return Entry.WidgetName != Name; });

			if (TestEqual(TEXT("Both events in the timeline"), Entries.Num(), 2))
			{
				TestEqual(TEXT("Oldest entry first"), Entries[0].EventType, ECommonUIToolsetEventType::Activated);
				TestEqual(TEXT("Newest entry last"), Entries[1].EventType, ECommonUIToolsetEventType::Deactivated);
				TestTrue(TEXT("Sequence numbers ascend"), Entries[0].Seq < Entries[1].Seq);
			}
		});

		// The timeline is the digest entry point and never symbolicates, so it has to drop the frames
		// even when the event logger captured them - otherwise it reports a callstack field it never fills.
		It(TEXT("leaves callstacks out of the timeline even when they were captured"), [this]()
		{
			const FString Name = UniqueName(TEXT("TimelineCallstackWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			UCommonUIToolset::StartEventLogging(/*bCaptureCallstacks=*/true);
			Widget->ActivateWidget();
			UCommonUIToolset::StopEventLogging();

			TArray<FCommonUIEvent> Entries = UCommonUIToolset::GetEventTimeline();
			Entries.RemoveAll([&Name](const FCommonUIEvent& Entry) { return Entry.WidgetName != Name; });

			if (TestEqual(TEXT("The activation is in the timeline"), Entries.Num(), 1))
			{
				TestEqual(TEXT("No callstack frames"), Entries[0].Callstack.Num(), 0);
			}
		});

		It(TEXT("keeps the most recent entries when the timeline is capped"), [this]()
		{
			const FString Name = UniqueName(TEXT("CappedTimelineWidget"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);

			UCommonUIToolset::StartEventLogging();
			Widget->ActivateWidget();
			Widget->DeactivateWidget();
			UCommonUIToolset::StopEventLogging();

			const TArray<FCommonUIEvent> Entries = UCommonUIToolset::GetEventTimeline(1);
			if (TestEqual(TEXT("MaxCount caps the timeline"), Entries.Num(), 1))
			{
				TestEqual(TEXT("The most recent entry is kept"), Entries[0].WidgetName, Name);
				TestEqual(TEXT("The most recent entry is the deactivation"), Entries[0].EventType, ECommonUIToolsetEventType::Deactivated);
			}
		});

		It(TEXT("raises for an unknown event type filter"), [this]()
		{
			TArray<FCommonUIEvent> Events;
			const FString EventsError = CaptureError([&Events]()
			{
				Events = UCommonUIToolset::GetLoggedEvents(TEXT(""), TEXT("NotAnEventType"));
			});
			TestTrue(TEXT("Unknown filter raises"), EventsError.Contains(TEXT("Unknown EventTypeFilter")));
			TestTrue(TEXT("The error lists the accepted values"), EventsError.Contains(TEXT("Activated")));
			TestEqual(TEXT("Unknown filter yields nothing"), Events.Num(), 0);

			TArray<FCommonUIEvent> Timeline;
			const FString TimelineError = CaptureError([&Timeline]()
			{
				Timeline = UCommonUIToolset::GetEventTimeline(200, TEXT("NotAnEventType"));
			});
			TestTrue(TEXT("Unknown filter raises for the timeline too"), TimelineError.Contains(TEXT("Unknown EventTypeFilter")));
			TestEqual(TEXT("Unknown filter yields no timeline"), Timeline.Num(), 0);
		});
	});

	Describe(TEXT("Shared row formatting"), [this]()
	{
		// The enum, the name table and the filter menu are three separate lists over the same event
		// types. Adding or dropping a type touches all three, and a mismatch is silent: the filter
		// menu would offer a row labelled Unknown, or a name the filter params reject.
		It(TEXT("names and parses every event type the enum declares"), [this]()
		{
			for (int32 TypeIndex = 0; TypeIndex <= (int32)ECommonUIToolsetEventType::FocusRedirected; ++TypeIndex)
			{
				const ECommonUIToolsetEventType Type = (ECommonUIToolsetEventType)TypeIndex;
				const FString Name = CommonUIToolsetTypes::EventTypeName(Type);
				TestNotEqual(*FString::Printf(TEXT("Type %d has a name"), TypeIndex), Name, FString(TEXT("Unknown")));

				ECommonUIToolsetEventType Parsed = ECommonUIToolsetEventType::Activated;
				if (TestTrue(*FString::Printf(TEXT("%s parses back"), *Name), CommonUIToolsetTypes::ParseEventType(Name, Parsed)))
				{
					TestEqual(*FString::Printf(TEXT("%s round-trips"), *Name), Parsed, Type);
				}
				TestTrue(*FString::Printf(TEXT("%s is offered as a filter value"), *Name),
					CommonUIToolsetTypes::AllEventTypeNames().Contains(Name));
			}
		});

		// The reason is the only part of a redirect entry that says which CommonUI mechanism moved
		// focus, so an unnamed one would leave the reader unable to tell a desired-focus redirect
		// from a fallback - the distinction the category exists to make.
		It(TEXT("names every focus redirect reason distinctly"), [this]()
		{
			const ECommonUIFocusRedirectReason Reasons[] =
			{
				ECommonUIFocusRedirectReason::AutoRestore,
				ECommonUIFocusRedirectReason::DesiredFocusTarget,
				ECommonUIFocusRedirectReason::LeafmostWidgetFallback,
				ECommonUIFocusRedirectReason::GameViewportFallback,
				ECommonUIFocusRedirectReason::SelfSetFocusAccepted
			};

			TSet<FString> SeenNames;
			for (ECommonUIFocusRedirectReason Reason : Reasons)
			{
				const FString Name = CommonUIQuery::FocusRedirectReasonToString(Reason);
				TestNotEqual(TEXT("Reason has a name"), Name, FString(TEXT("Unknown")));
				TestFalse(*FString::Printf(TEXT("%s is not a duplicate"), *Name), SeenNames.Contains(Name));
				SeenNames.Add(Name);
			}
		});
	});

	Describe(TEXT("Widget addressing"), [this]()
	{
		It(TEXT("resolves an unambiguous substring case-insensitively"), [this]()
		{
			const FString Stem = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UCommonActivatableWidget* Alpha = MakeWidget(FString::Printf(TEXT("Alpha_%s"), *Stem));
			UCommonActivatableWidget* Beta = MakeWidget(FString::Printf(TEXT("Beta_%s"), *Stem));

			// Deliberately a partial name in the wrong case, so this exercises the substring path.
			const FString Query = FString::Printf(TEXT("alpha_%s"), *Stem.Left(8).ToLower());

			FString Error;
			UCommonActivatableWidget* Found = CommonUIQuery::SelectActivatableWidgetByName(
				{ Alpha, Beta }, Query, INDEX_NONE, ECommonUIActivationRequirement::Any, Error);

			TestSamePtr(TEXT("Resolved the matching widget"), Found, Alpha);
			TestEqual(TEXT("No error raised"), Error, FString());
		});

		It(TEXT("prefers an exact name over the widgets it is a prefix of"), [this]()
		{
			const FString Stem = FString::Printf(TEXT("Prefix_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			UCommonActivatableWidget* Exact = MakeWidget(Stem);
			UCommonActivatableWidget* Longer = MakeWidget(Stem + TEXT("_Suffix"));

			FString Error;
			UCommonActivatableWidget* Found = CommonUIQuery::SelectActivatableWidgetByName(
				{ Exact, Longer }, Stem, INDEX_NONE, ECommonUIActivationRequirement::Any, Error);

			TestSamePtr(TEXT("The exact match wins"), Found, Exact);
			TestEqual(TEXT("No ambiguity error"), Error, FString());
		});

		It(TEXT("fails with the candidate list when the name is ambiguous"), [this]()
		{
			const FString Stem = FString::Printf(TEXT("Ambiguous_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			UCommonActivatableWidget* Alpha = MakeWidget(Stem + TEXT("_Alpha"));
			UCommonActivatableWidget* Beta = MakeWidget(Stem + TEXT("_Beta"));

			FString Error;
			UCommonActivatableWidget* Found = CommonUIQuery::SelectActivatableWidgetByName(
				{ Alpha, Beta }, Stem, INDEX_NONE, ECommonUIActivationRequirement::Any, Error);

			TestNull(TEXT("Ambiguous name resolves nothing"), Found);
			TestTrue(TEXT("The error names the ambiguity"), Error.Contains(TEXT("Ambiguous widget name")));
			TestTrue(TEXT("The error lists the first candidate"), Error.Contains(Alpha->GetName()));
			TestTrue(TEXT("The error lists the second candidate"), Error.Contains(Beta->GetName()));
		});

		It(TEXT("fails with the live widgets when nothing matches"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("Unmatched")));

			FString Error;
			UCommonActivatableWidget* Found = CommonUIQuery::SelectActivatableWidgetByName(
				{ Widget }, TEXT("NoWidgetIsNamedThis"), INDEX_NONE, ECommonUIActivationRequirement::Any, Error);

			TestNull(TEXT("Unknown name resolves nothing"), Found);
			TestTrue(TEXT("The error reports no match"), Error.Contains(TEXT("No live activatable widget matching")));
			TestTrue(TEXT("The error lists the live widgets"), Error.Contains(Widget->GetName()));
		});

		It(TEXT("skips widgets that fail the activation requirement"), [this]()
		{
			const FString Name = UniqueName(TEXT("AlreadyActive"));
			UCommonActivatableWidget* Widget = MakeWidget(Name);
			Widget->ActivateWidget();

			FString InactiveError;
			UCommonActivatableWidget* AsInactive = CommonUIQuery::SelectActivatableWidgetByName(
				{ Widget }, Name, INDEX_NONE, ECommonUIActivationRequirement::MustBeInactive, InactiveError);
			TestNull(TEXT("An active widget is not addressable as inactive"), AsInactive);
			TestTrue(TEXT("The error says which state was required"), InactiveError.Contains(TEXT("No live inactive activatable widget")));

			FString ActiveError;
			UCommonActivatableWidget* AsActive = CommonUIQuery::SelectActivatableWidgetByName(
				{ Widget }, Name, INDEX_NONE, ECommonUIActivationRequirement::MustBeActive, ActiveError);
			TestSamePtr(TEXT("An active widget is addressable as active"), AsActive, Widget);
			TestEqual(TEXT("No error raised"), ActiveError, FString());
		});

		It(TEXT("rejects an empty name"), [this]()
		{
			FString Error;
			UCommonActivatableWidget* Found = CommonUIQuery::SelectActivatableWidgetByName(
				{}, TEXT(""), INDEX_NONE, ECommonUIActivationRequirement::Any, Error);

			TestNull(TEXT("An empty name resolves nothing"), Found);
			TestTrue(TEXT("The error explains what to pass"), Error.Contains(TEXT("WidgetName is empty")));
		});

		It(TEXT("names the player scope it searched"), [this]()
		{
			FString Error;
			CommonUIQuery::SelectActivatableWidgetByName(
				{}, TEXT("Anything"), /*LocalPlayerIndex=*/1, ECommonUIActivationRequirement::Any, Error);

			TestTrue(TEXT("The error names the player scope"), Error.Contains(TEXT("for local player 1")));
		});
	});

	Describe(TEXT("Input type locks"), [this]()
	{
		It(TEXT("raises for an unknown input type before touching the session"), [this]()
		{
			const FString Error = CaptureError([]()
			{
				UCommonUIToolset::SetInputTypeLock(TEXT("Telepathy"));
			});
			TestTrue(TEXT("Unknown input type raises"), Error.Contains(TEXT("Unknown InputType 'Telepathy'")));
			TestTrue(TEXT("The error lists the accepted values"), Error.Contains(TEXT("Gamepad")));
		});

		It(TEXT("raises for an empty reason"), [this]()
		{
			const FString Error = CaptureError([]()
			{
				UCommonUIToolset::SetInputTypeLock(TEXT("Gamepad"), TEXT(""));
			});
			TestTrue(TEXT("An empty reason raises"), Error.Contains(TEXT("Reason is empty")));
		});
	});

	Describe(TEXT("No PIE session"), [this]()
	{
		It(TEXT("raises for every tool that needs a session"), [this]()
		{
			if (IsPIERunning())
			{
				AddInfo(TEXT("Skipped: a PIE session is running, so the no-session error paths are unreachable."));
				return;
			}

			const FString TreeError = CaptureError([]() { UCommonUIToolset::GetActivatableTree(); });
			TestTrue(TEXT("GetActivatableTree raises"), TreeError.Contains(TEXT("No PIE session")));

			const FString RoutingError = CaptureError([]() { UCommonUIToolset::GetInputRoutingState(); });
			TestTrue(TEXT("GetInputRoutingState raises"), RoutingError.Contains(TEXT("No PIE session")));

			const FString FocusError = CaptureError([]() { UCommonUIToolset::GetFocusState(); });
			TestTrue(TEXT("GetFocusState raises"), FocusError.Contains(TEXT("No PIE session")));

			const FString BindingsError = CaptureError([]() { UCommonUIToolset::GetActionBindings(); });
			TestTrue(TEXT("GetActionBindings raises"), BindingsError.Contains(TEXT("No PIE session")));

			const FString ActivateError = CaptureError([]() { UCommonUIToolset::ActivateWidget(TEXT("Anything")); });
			TestTrue(TEXT("ActivateWidget raises"), ActivateError.Contains(TEXT("No PIE session")));

			const FString RefreshError = CaptureError([]() { UCommonUIToolset::RefreshActiveRootFocus(); });
			TestTrue(TEXT("RefreshActiveRootFocus raises"), RefreshError.Contains(TEXT("No PIE session")));

			const FString LockError = CaptureError([]() { UCommonUIToolset::SetInputTypeLock(TEXT("Gamepad")); });
			TestTrue(TEXT("SetInputTypeLock raises"), LockError.Contains(TEXT("No PIE session")));

			const FString VisualizationError = CaptureError([]() { UCommonUIToolset::SetTreeVisualization(true); });
			TestTrue(TEXT("SetTreeVisualization raises"), VisualizationError.Contains(TEXT("No PIE session")));
		});

		It(TEXT("disables the visualization without raising"), [this]()
		{
			const FString Error = CaptureError([]() { UCommonUIToolset::SetTreeVisualization(false); });
			TestEqual(TEXT("Disabling an already-disabled overlay is silent"), Error, FString());
			TestFalse(TEXT("The overlay is disabled"), FCommonUITreeVisualizer::Get().IsEnabled());
		});
	});

	Describe(TEXT("ClassifyOverlayEntries"), [this]()
	{
		It(TEXT("ranks the leafmost node above the active root and the active root above plain activations"), [this]()
		{
			UCommonActivatableWidget* Leafmost = MakeWidget(UniqueName(TEXT("Leafmost")));
			UCommonActivatableWidget* ActiveRoot = MakeWidget(UniqueName(TEXT("ActiveRoot")));
			UCommonActivatableWidget* InRoot = MakeWidget(UniqueName(TEXT("InRoot")));
			UCommonActivatableWidget* OutsideRoot = MakeWidget(UniqueName(TEXT("OutsideRoot")));
			for (UCommonActivatableWidget* Widget : { Leafmost, ActiveRoot, InRoot, OutsideRoot })
			{
				Widget->ActivateWidget();
			}

			FCommonUIClassificationInput Input;
			Input.ActiveRootWidgetName = ActiveRoot->GetName();
			Input.Leafmost = Leafmost;
			Input.Widgets = {
				{ Leafmost, /*bIsInActiveRoot=*/true },
				{ ActiveRoot, /*bIsInActiveRoot=*/true },
				{ InRoot, /*bIsInActiveRoot=*/true },
				{ OutsideRoot, /*bIsInActiveRoot=*/false }
			};

			TArray<FCommonUIOverlayEntry> Entries;
			ClassifyOverlayEntries(Input, Entries);

			TestEqual(TEXT("One entry per widget"), Entries.Num(), 4);

			const FCommonUIOverlayEntry* LeafmostEntry = FindEntry(Entries, Leafmost);
			const FCommonUIOverlayEntry* ActiveRootEntry = FindEntry(Entries, ActiveRoot);
			const FCommonUIOverlayEntry* InRootEntry = FindEntry(Entries, InRoot);
			const FCommonUIOverlayEntry* OutsideRootEntry = FindEntry(Entries, OutsideRoot);

			if (TestNotNull(TEXT("Leafmost has an entry"), LeafmostEntry))
			{
				TestEqual(TEXT("Leafmost classified as leafmost"), LeafmostEntry->State, ECommonUIOverlayState::Leafmost);
			}
			if (TestNotNull(TEXT("Active root has an entry"), ActiveRootEntry))
			{
				TestEqual(TEXT("Active root classified as the boundary"), ActiveRootEntry->State, ECommonUIOverlayState::ActiveRootBoundary);
			}
			if (TestNotNull(TEXT("In-root widget has an entry"), InRootEntry))
			{
				TestEqual(TEXT("In-root activation classified as activated"), InRootEntry->State, ECommonUIOverlayState::Activated);
				TestTrue(TEXT("The label names the widget"), InRootEntry->Label.Contains(InRoot->GetName()));
				TestTrue(TEXT("The label names the class"), InRootEntry->Label.Contains(TEXT("CommonActivatableWidget")));
				TestTrue(TEXT("The label names the state"), InRootEntry->Label.Contains(LexToString(ECommonUIOverlayState::Activated)));
			}
			if (TestNotNull(TEXT("Out-of-root widget has an entry"), OutsideRootEntry))
			{
				TestEqual(TEXT("Out-of-root activation classified separately"), OutsideRootEntry->State, ECommonUIOverlayState::ActivatedOutsideActiveRoot);
			}
		});

		It(TEXT("classifies the leafmost node even when it is also the active root"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("LeafmostRoot")));
			Widget->ActivateWidget();

			FCommonUIClassificationInput Input;
			Input.ActiveRootWidgetName = Widget->GetName();
			Input.Leafmost = Widget;
			Input.Widgets = { { Widget, /*bIsInActiveRoot=*/true } };

			TArray<FCommonUIOverlayEntry> Entries;
			ClassifyOverlayEntries(Input, Entries);

			if (TestEqual(TEXT("One entry"), Entries.Num(), 1))
			{
				TestEqual(TEXT("Leafmost outranks the active root boundary"), Entries[0].State, ECommonUIOverlayState::Leafmost);
			}
		});

		It(TEXT("omits deactivated widgets unless they are asked for"), [this]()
		{
			UCommonActivatableWidget* Inactive = MakeWidget(UniqueName(TEXT("Inactive")));

			FCommonUIClassificationInput Input;
			Input.Widgets = { { Inactive, /*bIsInActiveRoot=*/false } };

			TArray<FCommonUIOverlayEntry> Omitted;
			ClassifyOverlayEntries(Input, Omitted);
			TestEqual(TEXT("Deactivated widgets are omitted by default"), Omitted.Num(), 0);

			Input.bIncludeInactive = true;
			TArray<FCommonUIOverlayEntry> Included;
			ClassifyOverlayEntries(Input, Included);
			if (TestEqual(TEXT("Deactivated widgets are included on request"), Included.Num(), 1))
			{
				TestEqual(TEXT("Classified as deactivated"), Included[0].State, ECommonUIOverlayState::Deactivated);
			}
		});

		It(TEXT("emits the desired focus target and the actual Slate focus"), [this]()
		{
			UCommonActivatableWidget* DesiredFocusTarget = MakeWidget(UniqueName(TEXT("DesiredFocus")));
			const TSharedRef<SWidget> FocusedSlateWidget = SNew(SBox);

			FCommonUIClassificationInput Input;
			Input.DesiredFocusTarget = DesiredFocusTarget;
			Input.FocusedSlateWidget = FocusedSlateWidget;

			TArray<FCommonUIOverlayEntry> Entries;
			ClassifyOverlayEntries(Input, Entries);

			if (TestEqual(TEXT("One entry per focus target"), Entries.Num(), 2))
			{
				TestEqual(TEXT("The desired focus target is reported"), Entries[0].State, ECommonUIOverlayState::DesiredFocusTarget);
				TestSamePtr(TEXT("It points at the UMG widget"), Entries[0].UMGWidget.Get(), static_cast<const UWidget*>(DesiredFocusTarget));
				TestEqual(TEXT("The Slate focus is reported"), Entries[1].State, ECommonUIOverlayState::SlateFocus);
				TestTrue(TEXT("It points at the Slate widget"), Entries[1].SlateWidget.Pin() == FocusedSlateWidget);
				TestTrue(TEXT("The label names the Slate widget type"), Entries[1].Label.Contains(TEXT("SBox")));
			}
		});

		It(TEXT("labels the owning player when asked"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("PlayerLabelled")));
			Widget->ActivateWidget();

			FCommonUIClassificationInput Input;
			Input.LocalPlayerIndex = 1;
			Input.bLabelPlayerIndex = true;
			Input.Widgets = { { Widget, /*bIsInActiveRoot=*/true } };

			TArray<FCommonUIOverlayEntry> Entries;
			ClassifyOverlayEntries(Input, Entries);

			if (TestEqual(TEXT("One entry"), Entries.Num(), 1))
			{
				TestTrue(TEXT("The label carries the player suffix"), Entries[0].Label.Contains(TEXT("[P1]")));
			}
		});

		It(TEXT("appends to the entries it is given"), [this]()
		{
			UCommonActivatableWidget* Widget = MakeWidget(UniqueName(TEXT("Appended")));
			Widget->ActivateWidget();

			FCommonUIClassificationInput Input;
			Input.Widgets = { { Widget, /*bIsInActiveRoot=*/true } };

			TArray<FCommonUIOverlayEntry> Entries;
			Entries.AddDefaulted();
			ClassifyOverlayEntries(Input, Entries);

			TestEqual(TEXT("Existing entries are preserved so callers can accumulate across players"), Entries.Num(), 2);
		});

		It(TEXT("skips null widgets"), [this]()
		{
			FCommonUIClassificationInput Input;
			Input.bIncludeInactive = true;
			Input.Widgets = { FCommonUIClassificationWidget() };

			TArray<FCommonUIOverlayEntry> Entries;
			ClassifyOverlayEntries(Input, Entries);

			TestEqual(TEXT("A stale candidate produces no entry"), Entries.Num(), 0);
		});
	});

	Describe(TEXT("PlaceOverlayLabel"), [this]()
	{
		const FVector2f OverlaySize(1920.0f, 1080.0f);
		const FVector2f LabelSize(200.0f, 14.0f);

		It(TEXT("sits above the outline when there is room"), [this, OverlaySize, LabelSize]()
		{
			const FSlateRect Target(100.0f, 500.0f, 400.0f, 600.0f);
			const FSlateRect Placed = PlaceOverlayLabel(Target, LabelSize, OverlaySize, {});

			TestTrue(TEXT("The label is above the outline"), Placed.Bottom <= Target.Top);
			TestEqual(TEXT("It is left-aligned with the outline"), Placed.Left, Target.Left);
		});

		It(TEXT("stays on screen for a widget flush against the top"), [this, OverlaySize, LabelSize]()
		{
			const FSlateRect Target(100.0f, 0.0f, 400.0f, 100.0f);
			const FSlateRect Placed = PlaceOverlayLabel(Target, LabelSize, OverlaySize, {});

			TestTrue(TEXT("The label does not run off the top"), Placed.Top >= 0.0f);
			TestTrue(TEXT("It falls back inside the outline rather than above it"), Placed.Top >= Target.Top);
		});

		It(TEXT("clamps a label that would run off the right edge"), [this, OverlaySize, LabelSize]()
		{
			const FSlateRect Target(OverlaySize.X - 20.0f, 500.0f, OverlaySize.X, 600.0f);
			const FSlateRect Placed = PlaceOverlayLabel(Target, LabelSize, OverlaySize, {});

			TestTrue(TEXT("The label stays within the viewport width"), Placed.Right <= OverlaySize.X);
			TestTrue(TEXT("It is shifted left to fit"), Placed.Left < Target.Left);
		});

		It(TEXT("clamps a label that would run off the bottom"), [this, OverlaySize, LabelSize]()
		{
			const FSlateRect Target(100.0f, OverlaySize.Y - 4.0f, 400.0f, OverlaySize.Y);
			const FSlateRect Placed = PlaceOverlayLabel(Target, LabelSize, OverlaySize, {});

			TestTrue(TEXT("The label stays within the viewport height"), Placed.Bottom <= OverlaySize.Y);
		});

		It(TEXT("moves out of the way of an already-placed label"), [this, OverlaySize, LabelSize]()
		{
			// Two outlines sharing a top edge: the naive placement would put both labels on the
			// same pixels, which is the overlap the caller relies on this to resolve.
			const FSlateRect Target(100.0f, 500.0f, 400.0f, 600.0f);
			const FSlateRect First = PlaceOverlayLabel(Target, LabelSize, OverlaySize, {});
			const FSlateRect Second = PlaceOverlayLabel(Target, LabelSize, OverlaySize, { First });

			TestFalse(TEXT("The second label does not overlap the first"),
				FSlateRect::DoRectanglesIntersect(First, Second));
		});

		It(TEXT("keeps every label of a deep stack legible and on screen"), [this, OverlaySize, LabelSize]()
		{
			// A CommonUI stack nests many activatables at the same origin, so this is the realistic
			// worst case rather than a synthetic one.
			const FSlateRect Target(100.0f, 300.0f, 400.0f, 800.0f);

			TArray<FSlateRect> Occupied;
			for (int32 Index = 0; Index < 8; ++Index)
			{
				const FSlateRect Placed = PlaceOverlayLabel(Target, LabelSize, OverlaySize, Occupied);
				for (const FSlateRect& Existing : Occupied)
				{
					TestFalse(FString::Printf(TEXT("Label %d does not overlap an earlier one"), Index),
						FSlateRect::DoRectanglesIntersect(Placed, Existing));
				}
				TestTrue(FString::Printf(TEXT("Label %d stays on screen"), Index),
					Placed.Top >= 0.0f && Placed.Bottom <= OverlaySize.Y
					&& Placed.Left >= 0.0f && Placed.Right <= OverlaySize.X);
				Occupied.Add(Placed);
			}
		});

		It(TEXT("avoids the region the legend reserves"), [this, OverlaySize, LabelSize]()
		{
			// A widget in the top-left corner competes with the legend; the legend wins because it is
			// what makes a screenshot self-describing.
			const FSlateRect LegendRect(8.0f, 8.0f, 300.0f, 160.0f);
			const FSlateRect Target(8.0f, 8.0f, 400.0f, 200.0f);
			const FSlateRect Placed = PlaceOverlayLabel(Target, LabelSize, OverlaySize, { LegendRect });

			TestFalse(TEXT("The label does not land under the legend"),
				FSlateRect::DoRectanglesIntersect(Placed, LegendRect));
		});

		It(TEXT("still returns an on-screen rect when the label cannot fit anywhere"), [this]()
		{
			// Degenerate viewport: placement must not return something wildly off screen, since the
			// caller draws whatever comes back.
			const FVector2f TinyOverlay(50.0f, 20.0f);
			const FVector2f OversizedLabel(200.0f, 14.0f);
			const FSlateRect Target(0.0f, 0.0f, 50.0f, 20.0f);
			const FSlateRect Placed = PlaceOverlayLabel(Target, OversizedLabel, TinyOverlay, {});

			TestEqual(TEXT("It is pinned to the left edge"), Placed.Left, 0.0f);
			TestTrue(TEXT("It is pinned within the available height"), Placed.Top >= 0.0f && Placed.Top <= TinyOverlay.Y);
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
