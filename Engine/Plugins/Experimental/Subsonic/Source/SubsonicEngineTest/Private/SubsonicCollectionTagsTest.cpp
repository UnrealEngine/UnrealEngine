// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"
#include "Internationalization/Text.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicCollectionTags.h"
#include "SubsonicCollectionUtilities.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace UE::Subsonic::Test
{
	namespace CollectionTestPrivate
	{
		USubsonicEventCollection* MakeCollection()
		{
			return NewObject<USubsonicEventCollection>(GetTransientPackage());
		}

		// No public API authors event-own parameters, so reach the Parameters member by reflection.
		void AddEventOwnParameter(Core::FSubsonicEvent& Event, FName ParameterName)
		{
			const FStructProperty* ParametersProperty = CastField<FStructProperty>(
				Core::FSubsonicEvent::StaticStruct()->FindPropertyByName(Core::FSubsonicEvent::GetParametersPropertyName()));
			check(ParametersProperty != nullptr);

			FSubsonicParameterStore* Store = ParametersProperty->ContainerPtrToValuePtr<FSubsonicParameterStore>(&Event);
			Store->GetParameters().AddProperty(ParameterName, EPropertyBagPropertyType::Float);
		}
	}

	TEST_CLASS_WITH_FLAGS(SubsonicCollectionTagsTest, "Audio.Subsonic.Engine.CollectionAssetTags",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(DuplicateEventCarriesDescription)
		{
			Core::FSubsonicEvent Source;
			Source.SetDescription(FText::FromString(TEXT("Layered explosion with tail rumble")));

			Core::FSubsonicEvent Duplicate = Core::CollectionUtilities::DuplicateEvent(Source);
			ASSERT_THAT(IsTrue(Duplicate.GetDescription().ToString() == TEXT("Layered explosion with tail rumble")));

			// Independent copy: editing the duplicate does not change the source.
			Duplicate.SetDescription(FText::FromString(TEXT("changed")));
			ASSERT_THAT(IsTrue(Source.GetDescription().ToString() == TEXT("Layered explosion with tail rumble")));
		}

		TEST_METHOD(DuplicateForReuseKeepsEventParameterBindingsAndClearsCollectionBindings)
		{
			using namespace CollectionTestPrivate;
			USubsonicEventCollection* Collection = MakeCollection();
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(FName("Source"));

			const Core::FEventHandle EventHandle
			{
				.Collection = Collection->GetHandle(),
				.EventName = FName("Source")
			};

			// One action bound to two parameters: one the event owns (kept) and one that lives only at
			// the collection level (cleared, since the copy is grafted into another collection).
			if (Core::FSubsonicEventActionDefinition* ActionDef = Definition.AddAction(EventHandle))
			{
				ActionDef->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicEventAction_GeneratorSourcePlay>());
				if (Core::FSubsonicEventActionBase* ActionBase = ActionDef->GetMutableActionBase())
				{
					ActionBase->AddPropertyBinding(FName("EventParam"), FName("Context.Sound"));
					ActionBase->AddPropertyBinding(FName("CollectionParam"), FName("Context.Volume"));
				}
			}

			Core::FSubsonicEvent* MutableSource = Definition.FindMutableEvent(EventHandle);
			ASSERT_THAT(IsNotNull(MutableSource));
			AddEventOwnParameter(*MutableSource, FName("EventParam"));

			const Core::FSubsonicEvent* Source = Definition.FindEvent(FName("Source"));
			ASSERT_THAT(IsNotNull(Source));

			const Core::FSubsonicEvent Instance = Core::CollectionUtilities::DuplicateEventForReuse(*Source);

			ASSERT_THAT(AreEqual(1, Instance.GetActionCollection().Num()));
			const Core::FSubsonicEventActionBase* InstanceAction = Instance.GetActionCollection()[0].GetAction().GetPtr();
			ASSERT_THAT(IsNotNull(InstanceAction));
			ASSERT_THAT(IsTrue(InstanceAction->GetBindings().Contains(FName("EventParam"))));
			ASSERT_THAT(IsFalse(InstanceAction->GetBindings().Contains(FName("CollectionParam"))));
		}

		TEST_METHOD(DuplicateForReuseWithNoEventParametersClearsAllBindings)
		{
			using namespace CollectionTestPrivate;
			USubsonicEventCollection* Collection = MakeCollection();
			Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetMutableDefinition();
			Definition.AddEvent(FName("Source"));

			const Core::FEventHandle EventHandle
			{
				.Collection = Collection->GetHandle(),
				.EventName = FName("Source")
			};

			if (Core::FSubsonicEventActionDefinition* ActionDef = Definition.AddAction(EventHandle))
			{
				ActionDef->SetAction(TInstancedStruct<Core::FSubsonicEventActionBase>::Make<FSubsonicEventAction_GeneratorSourcePlay>());
				if (Core::FSubsonicEventActionBase* ActionBase = ActionDef->GetMutableActionBase())
				{
					ActionBase->AddPropertyBinding(FName("CollectionParam"), FName("Context.Sound"));
				}
			}

			// The source event declares no own parameters, so every binding resolved against the
			// collection and none survives the copy.
			const Core::FSubsonicEvent* Source = Definition.FindEvent(FName("Source"));
			ASSERT_THAT(IsNotNull(Source));

			const Core::FSubsonicEvent Instance = Core::CollectionUtilities::DuplicateEventForReuse(*Source);
			ASSERT_THAT(AreEqual(1, Instance.GetActionCollection().Num()));
			const Core::FSubsonicEventActionBase* InstanceAction = Instance.GetActionCollection()[0].GetAction().GetPtr();
			ASSERT_THAT(IsNotNull(InstanceAction));
			ASSERT_THAT(IsTrue(InstanceAction->GetBindings().IsEmpty()));
		}

		TEST_METHOD(CollectionEventInfoAssetTagRoundTripsEventsParametersAndParents)
		{
			Core::CollectionAssetTags::FCollectionEventInfoAssetTag Payload;
			Payload.LocalEvents = { FName("Apple"), FName("Banana") };
			Payload.LocalParameters = { FName("Gain"), FName("Pitch"), FName("Radius") };
			Payload.Parents = { FSoftObjectPath(TEXT("/Game/Audio/Base.Base")), FSoftObjectPath(TEXT("/Game/Audio/Mid.Mid")) };
			Payload.AudioHandleTags = { FName("Combat"), FName("Loud") };

			const FString Encoded = Core::CollectionAssetTags::EncodeCollectionGraph(Payload);

			Core::CollectionAssetTags::FCollectionEventInfoAssetTag Decoded;
			Core::CollectionAssetTags::DecodeCollectionGraph(Encoded, Decoded);
			ASSERT_THAT(AreEqual(2, Decoded.LocalEvents.Num()));
			ASSERT_THAT(IsTrue(Decoded.LocalEvents[0] == FName("Apple")));
			ASSERT_THAT(IsTrue(Decoded.LocalEvents[1] == FName("Banana")));
			ASSERT_THAT(AreEqual(3, Decoded.LocalParameters.Num()));
			ASSERT_THAT(IsTrue(Decoded.LocalParameters[0] == FName("Gain")));
			ASSERT_THAT(IsTrue(Decoded.LocalParameters[2] == FName("Radius")));
			ASSERT_THAT(AreEqual(2, Decoded.Parents.Num()));
			ASSERT_THAT(IsTrue(Decoded.Parents[0] == FSoftObjectPath(TEXT("/Game/Audio/Base.Base"))));
			ASSERT_THAT(IsTrue(Decoded.Parents[1] == FSoftObjectPath(TEXT("/Game/Audio/Mid.Mid"))));

			// Tag spelling counts in the editor, and FName equality ignores case.
			ASSERT_THAT(AreEqual(2, Decoded.AudioHandleTags.Num()));
			ASSERT_THAT(AreEqual(FString(TEXT("Combat")), Decoded.AudioHandleTags[0].ToString()));
			ASSERT_THAT(AreEqual(FString(TEXT("Loud")), Decoded.AudioHandleTags[1].ToString()));
		}

		TEST_METHOD(CollectionEventInfoAssetTagEmptyRoundTripsEmpty)
		{
			// A missing / empty tag value decodes to an empty payload, clearing any prior contents.
			Core::CollectionAssetTags::FCollectionEventInfoAssetTag Decoded;
			Decoded.LocalEvents.Add(FName("Stale"));
			Decoded.LocalParameters.Add(FName("Stale"));
			Decoded.Parents.Add(FSoftObjectPath(TEXT("/Game/Stale.Stale")));
			Core::CollectionAssetTags::DecodeCollectionGraph(FString(), Decoded);
			ASSERT_THAT(IsTrue(Decoded.LocalEvents.IsEmpty()));
			ASSERT_THAT(IsTrue(Decoded.LocalParameters.IsEmpty()));
			ASSERT_THAT(IsTrue(Decoded.Parents.IsEmpty()));

			// A round-trip of an empty payload stays empty.
			Core::CollectionAssetTags::FCollectionEventInfoAssetTag RoundTrip;
			Core::CollectionAssetTags::DecodeCollectionGraph(Core::CollectionAssetTags::EncodeCollectionGraph(Core::CollectionAssetTags::FCollectionEventInfoAssetTag()), RoundTrip);
			ASSERT_THAT(IsTrue(RoundTrip.LocalEvents.IsEmpty()));
			ASSERT_THAT(IsTrue(RoundTrip.LocalParameters.IsEmpty()));
			ASSERT_THAT(IsTrue(RoundTrip.Parents.IsEmpty()));
		}

		TEST_METHOD(CollectionEventInfoAssetTagRoundTripsNamesWithReservedCharacters)
		{
			// Names containing the characters the struct encoding uses as delimiters / quotes must survive.
			Core::CollectionAssetTags::FCollectionEventInfoAssetTag Payload;
			Payload.LocalEvents = { FName(TEXT("Has,Comma")), FName(TEXT("Has\"Quote")), FName(TEXT("Has(Paren)")), FName(TEXT("Has Space")) };

			const FString Encoded = Core::CollectionAssetTags::EncodeCollectionGraph(Payload);

			Core::CollectionAssetTags::FCollectionEventInfoAssetTag Decoded;
			Core::CollectionAssetTags::DecodeCollectionGraph(Encoded, Decoded);
			ASSERT_THAT(AreEqual(Payload.LocalEvents.Num(), Decoded.LocalEvents.Num()));
			for (int32 Index = 0; Index < Payload.LocalEvents.Num(); ++Index)
			{
				ASSERT_THAT(IsTrue(Decoded.LocalEvents[Index] == Payload.LocalEvents[Index]));
			}
		}
	};
} // namespace UE::Subsonic::Test
