// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/ListView.h"
#include "Components/ListViewBase.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "../../Animation/Tests/WidgetAnimationTeardownTestWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::ListViewBaseTests
{
	/** Gives the tests access to the protected entry announcement members of UListViewBase. */
	struct FListViewBaseAccess : public UListViewBase
	{
		static TArray<TWeakObjectPtr<UUserWidget>>& GetEntriesToAnnounce(UListViewBase& ListView)
		{
			return ListView.*(&FListViewBaseAccess::GeneratedEntriesToAnnounce);
		}

		static void CallFinishGeneratingEntry(UListViewBase& ListView, UUserWidget& Entry)
		{
			(ListView.*(&FListViewBaseAccess::FinishGeneratingEntry))(Entry);
		}
	};

	/** A list view with queued entry widgets, and the entries announced through OnEntryWidgetGenerated in announcement order. */
	struct FAnnouncementFixture
	{
		TStrongObjectPtr<UWorld> World;
		TStrongObjectPtr<UListView> ListView;
		TArray<TStrongObjectPtr<UUserWidget>> Entries;
		TArray<UUserWidget*> AnnouncedEntries;

		/** Called for each announced entry, after it is recorded. */
		TFunction<void(FAnnouncementFixture&, UUserWidget&)> OnAnnounce;

		int32 NumFramesWaited = 0;

		TArray<TWeakObjectPtr<UUserWidget>>& GetEntriesToAnnounce() const
		{
			return FListViewBaseAccess::GetEntriesToAnnounce(*ListView);
		}
	};

	/** Creates a list view in a new game world (FinishGeneratingEntry only schedules the announcement with a world) and queues NumEntries entries. */
	TSharedRef<FAnnouncementFixture> CreateFixture(int32 NumEntries)
	{
		const TSharedRef<FAnnouncementFixture> Fixture = MakeShared<FAnnouncementFixture>();
		Fixture->World.Reset(UWorld::CreateWorld(EWorldType::Game, false));
		Fixture->ListView.Reset(NewObject<UListView>(Fixture->World.Get()));
		for (int32 Index = 0; Index < NumEntries; ++Index)
		{
			Fixture->Entries.Emplace(NewObject<UWidgetAnimationTeardownTestWidget>(GetTransientPackage()));
			Fixture->GetEntriesToAnnounce().Add(Fixture->Entries.Last().Get());
		}

		FAnnouncementFixture* const FixturePtr = &Fixture.Get();
		Fixture->ListView->OnEntryWidgetGenerated().AddLambda([FixturePtr](UUserWidget& Entry)
		{
			FixturePtr->AnnouncedEntries.Add(&Entry);
			if (FixturePtr->OnAnnounce)
			{
				FixturePtr->OnAnnounce(*FixturePtr, Entry);
			}
		});
		return Fixture;
	}

	/** Schedules the announcement of the queued entries, waits for it, then calls Check and destroys the fixture's world. */
	void AnnounceAndCheck(FAutomationTestBase& Test, const TSharedRef<FAnnouncementFixture>& Fixture, TFunction<void()> Check)
	{
		FListViewBaseAccess::CallFinishGeneratingEntry(*Fixture->ListView, *Fixture->Entries[0]);

		FAutomationTestBase* const TestPtr = &Test;
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>([TestPtr, Fixture, Check]()
		{
			constexpr int32 MaxFramesToWait = 100;
			if (Fixture->GetEntriesToAnnounce().Num() > 0 && ++Fixture->NumFramesWaited < MaxFramesToWait)
			{
				return false;
			}

			TestPtr->TestEqual(TEXT("The queue is empty after the announcement"), Fixture->GetEntriesToAnnounce().Num(), 0);
			Check();

			Fixture->OnAnnounce.Reset();
			Fixture->ListView->OnEntryWidgetGenerated().Clear();
			Fixture->World->DestroyWorld(false);
			return true;
		}));
	}
}

// GetOverscroll is Blueprint callable and returns 0 when the Slate widget does not exist.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FListViewBaseGetOverscrollWithoutSlateWidgetTest,
		"System.Engine.UMG.Components.ListViewBase.GetOverscrollWithoutSlateWidget",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FListViewBaseGetOverscrollWithoutSlateWidgetTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UListView> ListView(NewObject<UListView>(GetTransientPackage()));
	TestEqual(TEXT("GetOverscroll returns 0 before the Slate widget exists"), ListView->GetOverscroll(), 0.f);
	return true;
}

// Queued entries that became invalid without being released are skipped, and the entries after them are announced once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FListViewBaseAnnounceSkipsStaleEntriesTest,
		"System.Engine.UMG.Components.ListViewBase.AnnounceGeneratedEntriesSkipsStaleEntries",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FListViewBaseAnnounceSkipsStaleEntriesTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::ListViewBaseTests;

	const TSharedRef<FAnnouncementFixture> Fixture = CreateFixture(1);

	// Two entries marked as garbage ahead of the live one; stale weak pointers compare equal to each other.
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UUserWidget* StaleEntry = NewObject<UWidgetAnimationTeardownTestWidget>(GetTransientPackage());
		StaleEntry->MarkAsGarbage();
		Fixture->GetEntriesToAnnounce().Insert(TWeakObjectPtr<UUserWidget>(StaleEntry), 0);
	}
	UTEST_EQUAL(TEXT("Three entries are queued"), Fixture->GetEntriesToAnnounce().Num(), 3);

	AnnounceAndCheck(*this, Fixture, [this, Fixture]()
	{
		const TArray<UUserWidget*> ExpectedEntries = { Fixture->Entries[0].Get() };
		TestEqual(TEXT("Only the live entry is announced"), Fixture->AnnouncedEntries.Num(), ExpectedEntries.Num());
		TestTrue(TEXT("The live entry is announced once"), Fixture->AnnouncedEntries == ExpectedEntries);
	});
	return true;
}

// Entries released while an entry is announced (the announced entry itself, and an entry not announced yet) are not announced, and the others are announced once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FListViewBaseAnnounceWithEntriesRemovedTest,
		"System.Engine.UMG.Components.ListViewBase.AnnounceGeneratedEntriesWithEntriesRemovedDuringBroadcast",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FListViewBaseAnnounceWithEntriesRemovedTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::ListViewBaseTests;

	const TSharedRef<FAnnouncementFixture> Fixture = CreateFixture(5);
	Fixture->OnAnnounce = [](FAnnouncementFixture& InFixture, UUserWidget& Entry)
	{
		TArray<TWeakObjectPtr<UUserWidget>>& EntriesToAnnounce = InFixture.GetEntriesToAnnounce();
		if (&Entry == InFixture.Entries[1].Get())
		{
			// The announced entry and a later one are released, like rows released by HandleRowReleased.
			EntriesToAnnounce.Remove(&Entry);
			EntriesToAnnounce.Remove(InFixture.Entries[3].Get());
		}
	};

	AnnounceAndCheck(*this, Fixture, [this, Fixture]()
	{
		const TArray<UUserWidget*> ExpectedEntries = { Fixture->Entries[0].Get(), Fixture->Entries[1].Get(), Fixture->Entries[2].Get(), Fixture->Entries[4].Get() };
		TestEqual(TEXT("Every entry still queued is announced"), Fixture->AnnouncedEntries.Num(), ExpectedEntries.Num());
		TestTrue(TEXT("Every entry still queued is announced once, in order"), Fixture->AnnouncedEntries == ExpectedEntries);
	});
	return true;
}

// An entry queued while the entries are announced is announced once, after the entries queued before it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FListViewBaseAnnounceEntryQueuedDuringBroadcastTest,
		"System.Engine.UMG.Components.ListViewBase.AnnounceGeneratedEntriesWithEntryQueuedDuringBroadcast",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FListViewBaseAnnounceEntryQueuedDuringBroadcastTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::ListViewBaseTests;

	const TSharedRef<FAnnouncementFixture> Fixture = CreateFixture(2);
	Fixture->Entries.Emplace(NewObject<UWidgetAnimationTeardownTestWidget>(GetTransientPackage()));
	Fixture->OnAnnounce = [](FAnnouncementFixture& InFixture, UUserWidget& Entry)
	{
		if (&Entry == InFixture.Entries[0].Get())
		{
			FListViewBaseAccess::CallFinishGeneratingEntry(*InFixture.ListView, *InFixture.Entries[2]);
		}
	};

	AnnounceAndCheck(*this, Fixture, [this, Fixture]()
	{
		const TArray<UUserWidget*> ExpectedEntries = { Fixture->Entries[0].Get(), Fixture->Entries[1].Get(), Fixture->Entries[2].Get() };
		TestEqual(TEXT("Every entry is announced"), Fixture->AnnouncedEntries.Num(), ExpectedEntries.Num());
		TestTrue(TEXT("Every entry is announced once, in order"), Fixture->AnnouncedEntries == ExpectedEntries);
	});
	return true;
}

// Resetting the queue while an entry is announced stops the announcement of the remaining entries.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FListViewBaseAnnounceStopsWhenQueueResetTest,
		"System.Engine.UMG.Components.ListViewBase.AnnounceGeneratedEntriesStopsWhenQueueIsReset",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FListViewBaseAnnounceStopsWhenQueueResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::UMG::Private::ListViewBaseTests;

	const TSharedRef<FAnnouncementFixture> Fixture = CreateFixture(3);
	Fixture->OnAnnounce = [](FAnnouncementFixture& InFixture, UUserWidget& Entry)
	{
		// RegenerateAllEntries resets the queue the same way.
		InFixture.GetEntriesToAnnounce().Reset();
	};

	AnnounceAndCheck(*this, Fixture, [this, Fixture]()
	{
		const TArray<UUserWidget*> ExpectedEntries = { Fixture->Entries[0].Get() };
		TestEqual(TEXT("Only the first entry is announced"), Fixture->AnnouncedEntries.Num(), ExpectedEntries.Num());
		TestTrue(TEXT("The first entry is announced once"), Fixture->AnnouncedEntries == ExpectedEntries);
	});
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
