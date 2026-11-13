// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingMenu.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic::Editor::Test
{
	namespace BindingMenuTestPrivate
	{
		// No public API authors event-own parameters, so reach the Parameters member by reflection.
		FSubsonicParameterStore& GetEventParameters(Core::FSubsonicEvent& Event)
		{
			const FStructProperty* ParametersProperty = CastField<FStructProperty>(
				Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName()));
			check(ParametersProperty != nullptr);
			return *ParametersProperty->ContainerPtrToValuePtr<FSubsonicParameterStore>(&Event);
		}
	} // namespace BindingMenuTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicBindingMenuTest, "Audio.Subsonic.Editor",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(ABindingReadsTheEventsParameterBeforeTheCollections)
		{
			using namespace BindingMenu;
			using namespace BindingMenuTestPrivate;

			const FName EventName = "TestEvent";
			const FName OtherEventName = "OtherEvent";
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(EventName);
			Definition.AddEvent(OtherEventName);
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent({ .Collection = Collection->GetHandle(), .EventName = EventName });
			ASSERT_THAT(IsNotNull(Event));

			// A collection parameter, an event parameter, and a name both define.
			FInstancedPropertyBag& CollectionParameters = Definition.GetMutableParameters().GetParameters();
			CollectionParameters.AddProperty("Shared", EPropertyBagPropertyType::Float);
			CollectionParameters.AddProperty("Both", EPropertyBagPropertyType::Float);
			FInstancedPropertyBag& EventParameters = GetEventParameters(*Event).GetParameters();
			EventParameters.AddProperty("Local", EPropertyBagPropertyType::Float);
			EventParameters.AddProperty("Both", EPropertyBagPropertyType::Float);

			// The event's own parameter hides the collection's of its name, as the runtime binds them.
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Shared") == EParameterLevel::Collection));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Local") == EParameterLevel::Event));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Both") == EParameterLevel::Event));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Missing") == EParameterLevel::None));

			// So does a binding on a value both can drive, as the menu and the runtime read it.
			const FProperty* VolumeProperty = FSoundContainerPlaybackMetadata::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, Volume));
			ASSERT_THAT(IsNotNull(VolumeProperty));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Both", VolumeProperty) == EParameterLevel::Event));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Shared", VolumeProperty) == EParameterLevel::Collection));

			// Another event sees only the collection's.
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, OtherEventName, "Both") == EParameterLevel::Collection));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, OtherEventName, "Local") == EParameterLevel::None));
		}

		TEST_METHOD(AnEventParameterOfAnotherTypeLeavesTheCollectionsToBind)
		{
			using namespace BindingMenu;
			using namespace BindingMenuTestPrivate;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(EventName);
			Core::FSubsonicEvent* Event = Definition.FindMutableEvent({ .Collection = Collection->GetHandle(), .EventName = EventName });
			ASSERT_THAT(IsNotNull(Event));

			// A float field. An event object parameter cannot drive it, so the runtime passes over it to the collection's
			// float parameter of the same name, which the menu offers and the level names.
			const FProperty* VolumeProperty = FSoundContainerPlaybackMetadata::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, Volume));
			ASSERT_THAT(IsNotNull(VolumeProperty));
			GetEventParameters(*Event).GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Object, UObject::StaticClass());
			ASSERT_THAT(IsFalse(HasCompatibleParameter(Definition, EventName, *VolumeProperty)));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Gain", VolumeProperty) == EParameterLevel::None));

			Definition.GetMutableParameters().GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Float);
			ASSERT_THAT(IsTrue(HasCompatibleParameter(Definition, EventName, *VolumeProperty)));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Gain", VolumeProperty) == EParameterLevel::Collection));

			// Without a target, the event's own still comes first.
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Gain") == EParameterLevel::Event));
		}

		TEST_METHOD(AnAncestorParameterIsHiddenOnlyByAPublicOneOfItsName)
		{
			using namespace BindingMenu;

			const FName EventName = "TestEvent";
			USubsonicEventCollection* Parent = NewObject<USubsonicEventCollection>(GetTransientPackage());
			USubsonicEventCollection* Child = NewObject<USubsonicEventCollection>(GetTransientPackage());
			Core::FSubsonicEventCollectionDefinition& Definition = Child->GetMutableDefinition();
			Definition.AddEvent(EventName);
			Definition.AddReferencedCollection(TScriptInterface<Core::ISubsonicEventCollectionCore>(Parent));

			// An ancestor's float parameter, public, as a cooked build keeps it, drives a float field.
			const FProperty* VolumeProperty = FSoundContainerPlaybackMetadata::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FSoundContainerPlaybackMetadata, Volume));
			ASSERT_THAT(IsNotNull(VolumeProperty));
			Parent->GetMutableDefinition().GetMutableParameters().GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Float);
			Parent->GetMutableDefinition().GetMutableParameters().SetMemberAccess("Gain", ESubsonicMemberAccess::Public);
			ASSERT_THAT(IsTrue(HasCompatibleParameter(Definition, EventName, *VolumeProperty)));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Gain", VolumeProperty) == EParameterLevel::Collection));

			// The collection's own object of its name, private as a new parameter is, is passed over, as a cooked build
			// strips it.
			Definition.GetMutableParameters().GetParameters().AddProperty("Gain", EPropertyBagPropertyType::Object, UObject::StaticClass());
			ASSERT_THAT(IsTrue(HasCompatibleParameter(Definition, EventName, *VolumeProperty)));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Gain", VolumeProperty) == EParameterLevel::Collection));

			// Made public, it is the one parameter of the name a cooked build keeps, and it cannot drive the field, so
			// nothing is left to bind.
			Definition.GetMutableParameters().SetMemberAccess("Gain", ESubsonicMemberAccess::Public);
			ASSERT_THAT(IsFalse(HasCompatibleParameter(Definition, EventName, *VolumeProperty)));
			ASSERT_THAT(IsTrue(FindParameterLevel(Definition, EventName, "Gain", VolumeProperty) == EParameterLevel::None));
		}
	};
} // namespace UE::Subsonic::Editor::Test
