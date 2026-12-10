// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistry/AssetData.h"
#include "CQTest.h"
#include "SubsonicCollectionTags.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicHandles.h"
#include "UObject/Package.h"
#include "UObject/ScriptInterface.h"


namespace UE::Subsonic::Test
{
	namespace BrowserPreviewSettingsTestPrivate
	{
		const FName HitEventName = "Hit";
		const FName ImpactEventName = "Impact";

		// A transient collection with a public event of each name.
		USubsonicEventCollection* MakeCollection(TConstArrayView<FName> EventNames)
		{
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			for (const FName EventName : EventNames)
			{
				Collection->GetMutableDefinition().AddEvent(EventName);
			}
			return Collection;
		}

		Core::FSubsonicBrowserPreviewSettings MakeSettings(FName EventName, bool bEnableTimeout, float Timeout)
		{
			Core::FSubsonicBrowserPreviewSettings Settings;
			Settings.EventName = EventName;
			Settings.bEnableTimeout = bEnableTimeout;
			Settings.Timeout = Timeout;
			return Settings;
		}

		void SetPreviewEvent(USubsonicEventCollection& Collection, FName EventName)
		{
			Core::FSubsonicBrowserPreviewSettings Settings = Collection.GetDefinition().GetBrowserPreviewSettings();
			Settings.EventName = EventName;
			Collection.GetMutableDefinition().SetBrowserPreviewSettings(Settings);
		}

		FName GetPreviewEvent(const USubsonicEventCollection& Collection)
		{
			return Collection.GetDefinition().GetBrowserPreviewSettings().EventName;
		}

		Core::FEventHandle MakeEventHandle(const USubsonicEventCollection& Collection, FName EventName)
		{
			return { .Collection = Collection.GetHandle(), .EventName = EventName };
		}

		void SetPrivate(USubsonicEventCollection& Collection, FName EventName)
		{
			Core::FSubsonicEvent* Event = Collection.GetMutableDefinition().FindMutableEvent(MakeEventHandle(Collection, EventName));
			check(Event);
			Event->SetAccess(ESubsonicMemberAccess::Private);
		}

		FString GetPreviewEventTag(const USubsonicEventCollection& Collection)
		{
			FString Value;
			FAssetData(&Collection).GetTagValue(Core::CollectionAssetTags::TagName_BrowserPreviewEvent, Value);
			return Value;
		}
	} // namespace BrowserPreviewSettingsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicBrowserPreviewSettingsTest, "Audio.Subsonic.Engine.BrowserPreview",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(ANewCollectionHasNoPreviewAndNoTimeout)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			const USubsonicEventCollection* Collection = MakeCollection({ HitEventName });
			const Core::FSubsonicBrowserPreviewSettings& Settings = Collection->GetDefinition().GetBrowserPreviewSettings();
			ASSERT_THAT(IsTrue(Settings.EventName.IsNone()));
			ASSERT_THAT(IsFalse(Settings.bEnableTimeout));
			ASSERT_THAT(IsTrue(Settings.Timeout == 0.0f));
			ASSERT_THAT(IsTrue(GetPreviewEventTag(*Collection).IsEmpty()));
		}

		TEST_METHOD(OnlyAPublicEventOfTheEffectiveSetCanPreview)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection({ HitEventName });
			USubsonicEventCollection* Child = MakeCollection({ ImpactEventName });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			const Core::FSubsonicEventCollectionDefinition& Definition = Child->GetDefinition();
			ASSERT_THAT(IsTrue(Definition.CanBrowserPreviewEvent(ImpactEventName)));
			ASSERT_THAT(IsTrue(Definition.CanBrowserPreviewEvent(HitEventName)));
			ASSERT_THAT(IsFalse(Definition.CanBrowserPreviewEvent("Missing")));
			ASSERT_THAT(IsFalse(Definition.CanBrowserPreviewEvent(NAME_None)));

			SetPrivate(*Parent, HitEventName);
			ASSERT_THAT(IsFalse(Definition.CanBrowserPreviewEvent(HitEventName)));
		}

		TEST_METHOD(SettingsClampANegativeTimeoutAndMoveWithTheDefinition)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName });
			Collection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName, true, -2.0f));
			ASSERT_THAT(IsTrue(Collection->GetDefinition().GetBrowserPreviewSettings().Timeout == 0.0f));

			// Moved out and back, so the collection keeps its id and neither move unregisters it.
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.SetBrowserPreviewSettings(MakeSettings(HitEventName, true, 1.5f));
			Core::FSubsonicEventCollectionDefinition Moved;
			Moved = MoveTemp(Definition);
			ASSERT_THAT(IsTrue(Definition.GetBrowserPreviewSettings().EventName.IsNone()));
			ASSERT_THAT(IsTrue(Moved.GetBrowserPreviewSettings().EventName == HitEventName));

			Definition = MoveTemp(Moved);
			const Core::FSubsonicBrowserPreviewSettings& Settings = Definition.GetBrowserPreviewSettings();
			ASSERT_THAT(IsTrue(Settings.EventName == HitEventName));
			ASSERT_THAT(IsTrue(Settings.bEnableTimeout));
			ASSERT_THAT(IsTrue(Settings.Timeout == 1.5f));
			ASSERT_THAT(IsTrue(Moved.GetBrowserPreviewSettings().EventName.IsNone()));
		}

		TEST_METHOD(RemovingThePreviewEventClearsItAndRemovingAnotherDoesNot)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName, ImpactEventName });
			SetPreviewEvent(*Collection, HitEventName);

			ASSERT_THAT(IsTrue(Collection->GetMutableDefinition().RemoveEvent(MakeEventHandle(*Collection, ImpactEventName))));
			ASSERT_THAT(AreEqual(HitEventName, GetPreviewEvent(*Collection)));

			ASSERT_THAT(IsTrue(Collection->GetMutableDefinition().RemoveEvent(MakeEventHandle(*Collection, HitEventName))));
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Collection).IsNone()));
		}

		TEST_METHOD(ClearingAllEventsClearsALocalPreviewEventButNotAnInheritedOne)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName, ImpactEventName });
			SetPreviewEvent(*Collection, HitEventName);
			Collection->GetMutableDefinition().ClearEvents();
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Collection).IsNone()));

			USubsonicEventCollection* Parent = MakeCollection({ HitEventName });
			USubsonicEventCollection* Child = MakeCollection({ ImpactEventName });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			SetPreviewEvent(*Child, HitEventName);
			Child->GetMutableDefinition().ClearEvents();
			ASSERT_THAT(AreEqual(HitEventName, GetPreviewEvent(*Child)));
		}

		TEST_METHOD(RemovingAnOverrideKeepsThePublicInheritedEvent)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection({ HitEventName });
			USubsonicEventCollection* Child = MakeCollection({ HitEventName });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));
			SetPreviewEvent(*Child, HitEventName);

			ASSERT_THAT(IsTrue(Child->GetMutableDefinition().RemoveEvent(MakeEventHandle(*Child, HitEventName))));
			ASSERT_THAT(AreEqual(HitEventName, GetPreviewEvent(*Child)));

			// An override of an event its parent has private reverts to one the preview can't play.
			Child->GetMutableDefinition().AddEvent(HitEventName);
			SetPrivate(*Parent, HitEventName);
			ASSERT_THAT(IsTrue(Child->GetMutableDefinition().RemoveEvent(MakeEventHandle(*Child, HitEventName))));
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Child).IsNone()));
		}

		TEST_METHOD(AnAncestorTakingTheEventAwayClearsItOnRefresh)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection({ HitEventName, ImpactEventName });
			USubsonicEventCollection* Child = MakeCollection({ });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			SetPreviewEvent(*Child, HitEventName);
			Parent->GetMutableDefinition().RemoveEvent(MakeEventHandle(*Parent, HitEventName));
			Child->RefreshInheritedContent();
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Child).IsNone()));

			SetPreviewEvent(*Child, ImpactEventName);
			SetPrivate(*Parent, ImpactEventName);
			Child->RefreshInheritedContent();
			ASSERT_THAT(IsTrue(GetPreviewEvent(*Child).IsNone()));
		}

		TEST_METHOD(ClearingAStaleEventLeavesTheTimeout)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Collection = MakeCollection({ HitEventName });
			Collection->GetMutableDefinition().SetBrowserPreviewSettings(MakeSettings(HitEventName, true, 3.0f));
			ASSERT_THAT(IsFalse(Collection->GetMutableDefinition().ClearStaleBrowserPreviewEvent()));

			SetPrivate(*Collection, HitEventName);
			ASSERT_THAT(IsTrue(Collection->GetMutableDefinition().ClearStaleBrowserPreviewEvent()));
			const Core::FSubsonicBrowserPreviewSettings& Settings = Collection->GetDefinition().GetBrowserPreviewSettings();
			ASSERT_THAT(IsTrue(Settings.EventName.IsNone()));
			ASSERT_THAT(IsTrue(Settings.bEnableTimeout));
			ASSERT_THAT(IsTrue(Settings.Timeout == 3.0f));
		}

		TEST_METHOD(TheAssetTagNamesOnlyAnEventThePreviewCanPlay)
		{
			using namespace BrowserPreviewSettingsTestPrivate;

			USubsonicEventCollection* Parent = MakeCollection({ HitEventName });
			USubsonicEventCollection* Child = MakeCollection({ });
			Child->GetMutableDefinition().AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			SetPreviewEvent(*Child, HitEventName);
			ASSERT_THAT(AreEqual(FString(TEXT("Hit")), GetPreviewEventTag(*Child)));

			// A preview event an ancestor made private, before any refresh cleared it, is left out of the tag.
			SetPrivate(*Parent, HitEventName);
			ASSERT_THAT(IsTrue(GetPreviewEventTag(*Child).IsEmpty()));
		}
	};
} // namespace UE::Subsonic::Test
