// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioDeviceManager.h"
#include "CQTest.h"
#include "Editor.h"
#include "Misc/Timespan.h"
#include "SSubsonicAuditionControls.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionBrowserPreview.h"
#include "SubsonicEventCollectionEditorSubsystem.h"
#include "SubsonicEventCollectionEdits.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicSoundContainer.h"
#include "Templates/SharedPointer.h"
#include "Tests/SubsonicEditorTestTransactions.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"


namespace UE::Subsonic::Editor::Test
{
	namespace EventCollectionBrowserPreviewTestPrivate
	{
		const FName HitEventName = "Hit";
		const FName ImpactEventName = "Impact";
		const FName LoopEventName = "Loop";

		// Transactional, as the editor makes every collection it opens; Modify records nothing without it.
		USubsonicEventCollection* MakeCollection(TConstArrayView<FName> EventNames)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage(), NAME_None, RF_Transactional);
			for (const FName EventName : EventNames)
			{
				Collection->GetMutableDefinition().AddEvent(EventName);
			}
			return Collection;
		}

		Core::FSubsonicBrowserPreviewSettings MakeSettings(FName EventName, bool bEnableTimeout = false, float Timeout = 0.0f)
		{
			Core::FSubsonicBrowserPreviewSettings Settings;
			Settings.EventName = EventName;
			Settings.bEnableTimeout = bEnableTimeout;
			Settings.Timeout = Timeout;
			return Settings;
		}

		FName GetPreviewEvent(const USubsonicEventCollection& Collection)
		{
			return Collection.GetDefinition().GetBrowserPreviewSettings().EventName;
		}

		bool HasAudioDevice()
		{
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			return GEditor && DeviceManager && DeviceManager->IsValidAudioDevice(GEditor->GetMainAudioDeviceID());
		}
	} // namespace EventCollectionBrowserPreviewTestPrivate

	TEST_CLASS_WITH_FLAGS(EventCollectionBrowserPreviewTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TUniquePtr<FScopedTestTransactionBuffer> TransactionBuffer;
		TSharedPtr<FEventCollectionBrowserPreview> Preview;
		TStrongObjectPtr<USubsonicEventCollection> TimedCollection;

		BEFORE_EACH()
		{
			ASSERT_THAT(IsNotNull(GEditor));
			TransactionBuffer = MakeUnique<FScopedTestTransactionBuffer>();
			Preview = MakeShared<FEventCollectionBrowserPreview>();
		}

		AFTER_EACH()
		{
			Preview.Reset();
			TimedCollection.Reset();
			TransactionBuffer.Reset();
		}

		TEST_METHOD(AScriptRenameMovesThePreviewEventAndARemoveClearsIt)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			USubsonicEventCollectionEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<USubsonicEventCollectionEditorSubsystem>();
			ASSERT_THAT(IsNotNull(Subsystem));

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName });
			Collection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName));

			Subsystem->RenameEvent(Collection, HitEventName, ImpactEventName);
			ASSERT_THAT(AreEqual(ImpactEventName, GetPreviewEvent(*Collection)));

			Subsystem->RemoveEvent(Collection, ImpactEventName);
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Collection).IsNone()));

			// The remove's undo brings the preview event back with the event.
			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			ASSERT_THAT(AreEqual(ImpactEventName, GetPreviewEvent(*Collection)));
		}

		TEST_METHOD(MakingThePreviewEventPrivateClearsIt)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			USubsonicEventCollectionEditorSubsystem* Subsystem = GEditor->GetEditorSubsystem<USubsonicEventCollectionEditorSubsystem>();
			ASSERT_THAT(IsNotNull(Subsystem));

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName, ImpactEventName });
			Collection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName));

			Subsystem->SetEventPublic(Collection, ImpactEventName, false);
			ASSERT_THAT(AreEqual(HitEventName, GetPreviewEvent(*Collection)));

			Subsystem->SetEventPublic(Collection, HitEventName, false);
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Collection).IsNone()));
		}

		TEST_METHOD(AParentRemovingAnInheritedPreviewEventClearsItInLoadedChildren)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection({ HitEventName, ImpactEventName });
			USubsonicEventCollection* Child = MakeCollection({ LoopEventName });
			USubsonicEventCollection* OtherChild = MakeCollection({ LoopEventName });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			OtherChild->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			Child->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName));
			OtherChild->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(LoopEventName));

			Parent->GetMutableDefinition().RemoveEvent({ .Collection = Parent->GetHandle(), .EventName = HitEventName });
			EventCollectionEdits::ClearStaleBrowserPreviewEventsOfDescendants(*Parent);
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Child).IsNone()));
			ASSERT_THAT(AreEqual(LoopEventName, GetPreviewEvent(*OtherChild)));
		}

		TEST_METHOD(TheMenuListsPublicEventsByNameWithInheritedOnesMarked)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection({ LoopEventName, ImpactEventName });
			USubsonicEventCollection* Child = MakeCollection({ HitEventName, "Secret" });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			Child->GetMutableDefinition().FindMutableEvent({ .Collection = Child->GetHandle(), .EventName = "Secret" })->SetAccess(ESubsonicMemberAccess::Private);

			const TArray<AuditionControls::FEventItemPtr> Items = AuditionControls::GatherPublicEvents(Child->GetDefinition());
			ASSERT_THAT(AreEqual(3, Items.Num()));
			ASSERT_THAT(AreEqual(HitEventName, Items[0]->Name));
			ASSERT_THAT(IsFalse(Items[0]->bIsInherited));
			ASSERT_THAT(AreEqual(ImpactEventName, Items[1]->Name));
			ASSERT_THAT(IsTrue(Items[1]->bIsInherited));
			ASSERT_THAT(AreEqual(LoopEventName, Items[2]->Name));

			// Only a public event's auto-audition turns the transport's headphones blue.
			ASSERT_THAT(IsFalse(AuditionControls::HasAutoAuditionEvents(Child->GetDefinition())));
			Child->GetMutableDefinition().SetAutoAudition("Secret", true);
			ASSERT_THAT(IsFalse(AuditionControls::HasAutoAuditionEvents(Child->GetDefinition())));
			Child->GetMutableDefinition().SetAutoAudition(ImpactEventName, true);
			ASSERT_THAT(IsTrue(AuditionControls::HasAutoAuditionEvents(Child->GetDefinition())));

			const TArray<FString> Words = { TEXT("im"), TEXT("ACT") };
			ASSERT_THAT(IsTrue(AuditionControls::MatchesFilter(ImpactEventName, Words)));
			ASSERT_THAT(IsFalse(AuditionControls::MatchesFilter(HitEventName, Words)));
		}

		TEST_METHOD(SettingSeveralAutoAuditionsIsOneUndoableEdit)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName, ImpactEventName, LoopEventName });
			Collection->GetMutableDefinition().SetAutoAudition(LoopEventName, true);
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();

			const TArray<FName> EventNames = { HitEventName, ImpactEventName, LoopEventName };
			AuditionControls::SetAutoAudition(*Collection, EventNames, true);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));
			for (const FName EventName : EventNames)
			{
				ASSERT_THAT(IsTrue(Collection->GetDefinition().GetAutoAudition(EventName)));
			}

			// Nothing to change makes no edit.
			AuditionControls::SetAutoAudition(*Collection, EventNames, true);
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));

			AuditionControls::SetAutoAudition(*Collection, { HitEventName, LoopEventName }, false);
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer->GetUndoableTransactionCount()));
			ASSERT_THAT(IsFalse(Collection->GetDefinition().GetAutoAudition(HitEventName)));
			ASSERT_THAT(IsTrue(Collection->GetDefinition().GetAutoAudition(ImpactEventName)));
			ASSERT_THAT(IsFalse(Collection->GetDefinition().GetAutoAudition(LoopEventName)));
		}

		TEST_METHOD(APreviewSettingsChangeIsOneUndoableEdit)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName });
			const int32 TransactionCount = TransactionBuffer->GetUndoableTransactionCount();

			AuditionControls::SetBrowserPreviewSettings(*Collection, MakeSettings(HitEventName, true, 2.0f));
			ASSERT_THAT(AreEqual(TransactionCount + 1, TransactionBuffer->GetUndoableTransactionCount()));

			// The same settings again make no edit, nor does a negative timeout, which clamps to the zero there already.
			AuditionControls::SetBrowserPreviewSettings(*Collection, MakeSettings(HitEventName, true, 2.0f));
			AuditionControls::SetBrowserPreviewSettings(*Collection, MakeSettings(NAME_None));
			AuditionControls::SetBrowserPreviewSettings(*Collection, MakeSettings(NAME_None, false, -1.0f));
			ASSERT_THAT(AreEqual(TransactionCount + 2, TransactionBuffer->GetUndoableTransactionCount()));

			ASSERT_THAT(IsTrue(GEditor->UndoTransaction()));
			const Core::FSubsonicBrowserPreviewSettings& Settings = Collection->GetDefinition().GetBrowserPreviewSettings();
			ASSERT_THAT(AreEqual(HitEventName, Settings.EventName));
			ASSERT_THAT(IsTrue(Settings.bEnableTimeout));
			ASSERT_THAT(IsTrue(Settings.Timeout == 2.0f));
		}

		TEST_METHOD(APreviewPlaysUntilStoppedAndOnlyForAPublicPreviewEvent)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			if (!HasAudioDevice())
			{
				TestRunner->AddInfo(TEXT("Skipped: no audio device (e.g. -nosound)."));
				return;
			}

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName, ImpactEventName });
			USubsonicEventCollection* OtherCollection = MakeCollection({ HitEventName });

			// No preview event, nothing to play.
			ASSERT_THAT(IsFalse(Preview->Play(*Collection)));
			ASSERT_THAT(IsFalse(Preview->IsPlaying(FSoftObjectPath(Collection))));

			Collection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName));
			ASSERT_THAT(IsTrue(Preview->Play(*Collection)));
			ASSERT_THAT(IsTrue(Preview->IsPlaying(FSoftObjectPath(Collection))));
			ASSERT_THAT(IsFalse(Preview->IsPlaying(FSoftObjectPath(OtherCollection))));
			ASSERT_THAT(IsTrue(Preview->GetPlayingCollection() == Collection));

			// Another collection's preview takes its place.
			OtherCollection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName));
			ASSERT_THAT(IsTrue(Preview->Play(*OtherCollection)));
			ASSERT_THAT(IsFalse(Preview->IsPlaying(FSoftObjectPath(Collection))));
			ASSERT_THAT(IsTrue(Preview->IsPlaying(FSoftObjectPath(OtherCollection))));

			Preview->Stop();
			ASSERT_THAT(IsFalse(Preview->IsPlaying(FSoftObjectPath(OtherCollection))));
			ASSERT_THAT(IsNull(Preview->GetPlayingCollection()));

			// A private preview event, as a stale name would be, plays nothing.
			Collection->GetMutableDefinition().FindMutableEvent({ .Collection = Collection->GetHandle(), .EventName = HitEventName })->SetAccess(ESubsonicMemberAccess::Private);
			ASSERT_THAT(IsFalse(Preview->Play(*Collection)));
		}

		TEST_METHOD(TheSubsystemPlaysOnePreviewAtATime)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			if (!HasAudioDevice())
			{
				TestRunner->AddInfo(TEXT("Skipped: no audio device (e.g. -nosound)."));
				return;
			}

			USubsonicEditorSubsystem* EditorSubsystem = GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>();
			ASSERT_THAT(IsNotNull(EditorSubsystem));

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName });
			Collection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName));
			ASSERT_THAT(IsTrue(EditorSubsystem->PlayEventCollectionPreview(Collection)));
			ASSERT_THAT(IsTrue(EditorSubsystem->IsEventCollectionPreviewPlaying(Collection)));
			ASSERT_THAT(IsTrue(EditorSubsystem->IsEventCollectionPreviewPlayingAt(FSoftObjectPath(Collection))));

			// A sound container preview stops it.
			FSoundContainer Sounds;
			EditorSubsystem->PlaySoundContainerPreview(Sounds, 0);
			ASSERT_THAT(IsFalse(EditorSubsystem->IsEventCollectionPreviewPlaying(Collection)));

			ASSERT_THAT(IsTrue(EditorSubsystem->PlayEventCollectionPreview(Collection)));
			EditorSubsystem->StopEventCollectionPreview();
			ASSERT_THAT(IsFalse(EditorSubsystem->IsEventCollectionPreviewPlaying(Collection)));
			ASSERT_THAT(IsFalse(EditorSubsystem->PlayEventCollectionPreview(nullptr)));
		}

		TEST_METHOD(ATimeoutStopsThePreviewByItself)
		{
			using namespace EventCollectionBrowserPreviewTestPrivate;

			if (!HasAudioDevice())
			{
				TestRunner->AddInfo(TEXT("Skipped: no audio device (e.g. -nosound)."));
				return;
			}

			TimedCollection.Reset(MakeCollection({ HitEventName }));

			// A timeout that is off, or on at zero, leaves the preview playing.
			TimedCollection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName, false, 0.05f));
			ASSERT_THAT(IsTrue(Preview->Play(*TimedCollection)));

			TestCommandBuilder
				.WaitDelay(FTimespan::FromSeconds(0.2))
				.Do([this]()
				{
					using namespace EventCollectionBrowserPreviewTestPrivate;

					ASSERT_THAT(IsTrue(Preview->IsPlaying(FSoftObjectPath(TimedCollection.Get()))));
					TimedCollection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName, true, 0.0f));
					ASSERT_THAT(IsTrue(Preview->Play(*TimedCollection)));
				})
				.WaitDelay(FTimespan::FromSeconds(0.2))
				.Then([this]()
				{
					using namespace EventCollectionBrowserPreviewTestPrivate;

					ASSERT_THAT(IsTrue(Preview->IsPlaying(FSoftObjectPath(TimedCollection.Get()))));
					TimedCollection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName, true, 0.05f));
					ASSERT_THAT(IsTrue(Preview->Play(*TimedCollection)));
					ASSERT_THAT(IsTrue(Preview->IsPlaying(FSoftObjectPath(TimedCollection.Get()))));
				})
				.Until([this]()
				{
					return !Preview->IsPlaying(FSoftObjectPath(TimedCollection.Get()));
				}, FTimespan::FromSeconds(5.0))
				.Then([this]()
				{
					ASSERT_THAT(IsNull(Preview->GetPlayingCollection()));
				});
		}
	};
} // namespace UE::Subsonic::Editor::Test
