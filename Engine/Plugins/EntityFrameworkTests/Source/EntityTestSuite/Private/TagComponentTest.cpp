// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "SimulationEntity.h"
#include "TagComponent.h"
#include "TagComponentTestUtil.h"
#include "VerseVM/VVMExecutionContext.h"

#include "Simulation.Tags.read_tags.gen.h"
#include "Simulation.Tags.write_tags.gen.h"
#include "VerseTags.Tags.gen.h"

#define LOCTEXT_NAMESPACE "TagComponentTest"

#if WITH_AUTOMATION_WORKER

namespace FTagComponentTest
{
	// ContainsTag on the generated read_tags wrapper is <decides>, so it needs a failure context, see TestBeginPossess in PossessableComponentTest.
	static TOptional<EVerseTrue> ReadTagsContainsTag(TInterfaceInstance<verse::read_tags> ReadTags, verse::castable_subtype<verse::tag> TagType)
	{
		return FDecidesContext::Transact([&](FDecidesContext DecidesContext)
			{
				TIfNoRuntimeError<TOptional<EVerseTrue>> Result = ReadTags->ContainsTag(verse::FExecutionContext::GetActiveContext(), DecidesContext, TagType);
				return Result ? *Result : TOptional<EVerseTrue>{};
			});
	}

	static TOptional<FVerseTagKey> WriteTagsAddTag(TInterfaceInstance<verse::write_tags> WriteTags, TNonNullPtr<verse::tag> Tag)
	{
		FVerseTagKey Key;
		if (WriteTags->AddTag(verse::FExecutionContext::GetActiveContext(), Tag, Key) == EVerseNativeCallResult::Valid)
		{
			return Key;
		}
		return {};
	}

	static TOptional<EVerseTrue> WriteTagsRemoveTag(TInterfaceInstance<verse::write_tags> WriteTags, const FVerseTagKey& Key)
	{
		return FDecidesContext::Transact([&](FDecidesContext DecidesContext)
			{
				TIfNoRuntimeError<TOptional<EVerseTrue>> Result = WriteTags->RemoveTag(verse::FExecutionContext::GetActiveContext(), DecidesContext, Key);
				return Result ? *Result : TOptional<EVerseTrue>{};
			});
	}

	static bool ImplementsVerseInterface(const UObject* Object, const UClass* InterfaceClass)
	{
		return Object->GetClass()->ImplementsInterface(InterfaceClass);
	}

	BEGIN_DEFINE_SPEC(FTagComponentTestFixture, "SceneGraph.Entity.Component.TagComponent", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		DECLARE_TAG_COMPONENT_TEST_VARIABLES();
		verse::tag_component* TagComponent = nullptr;
	END_DEFINE_SPEC(FTagComponentTestFixture)

	void FTagComponentTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			INITIALIZE_TAG_COMPONENT_TEST_VARIABLES();

			TagComponent = NewObject<verse::tag_component>(World);
			check(TagComponent);
		});

		AfterEach([this]()
		{
			TagComponent = nullptr;

			UNINITIALIZE_TAG_COMPONENT_TEST_VARIABLES();

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("has_tags interface", [this]()
		{
			It("Add/RemoveTag via type", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess = TagComponent->RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with a parent tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that the return value from RemoveAllTags is correct."), bSuccess, TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess2 = TagComponent->RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that the return value from RemoveAllTags is correct when nothing was removed."), bSuccess2, TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(verse::tag::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(TagDucati->GetTagTypeInfo().GetInternalType().Get());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the same tag type as the tag that was added had"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("Add/RemoveTag via tag_key", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				auto K = TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess = TagComponent->RemoveTag(K);
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveTag is invoked with a tag_key"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that the return value from RemoveTag is correct."), bSuccess, TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess2 = TagComponent->RemoveTag(K);
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that the return value from RemoveTag is correct when nothing was removed."), bSuccess2, TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("Add/RemoveTag multiple tags", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with a parent tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTags is invoked with an unrelated parent tag type"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(verse::tag::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("Add/RemoveAllTagsExcept", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess = TagComponent->RemoveAllTagsExcept(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTagsExcept is invoked with a parent tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTagsExcept is invoked with an unrelated parent tag type"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that the return value from RemoveAllTagsExcept is correct."), bSuccess, TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess2 = TagComponent->RemoveAllTagsExcept(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that the return value from RemoveAllTagsExcept is correct when nothing was removed."), bSuccess2, TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("Add/RemoveAllTagsExcept (array)", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				TagComponent->AddTag(TagButterfly);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagButterfly->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess = TagComponent->RemoveAllTagsExcept({ verse::verse_tags_test_tag_vehicle_bike::StaticClass(), verse::verse_tags_test_tag_animal::StaticClass() });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTagsExcept is invoked with a parent tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTagsExcept is invoked with an unrelated parent tag type"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTagsExcept is invoked with a parent tag type"), TagComponent->ContainsTag(TagButterfly->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that the return value from RemoveAllTagsExcept is correct."), bSuccess, TOptional<EVerseTrue>{ EVerseTrue::Value });

				const TOptional<EVerseTrue> bSuccess2 = TagComponent->RemoveAllTagsExcept({ verse::verse_tags_test_tag_vehicle_bike::StaticClass(), verse::verse_tags_test_tag_animal::StaticClass() });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that the return value from RemoveAllTagsExcept is correct when nothing was removed."), bSuccess2, TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsTag", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the incorrect tag when no tags are added"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the incorrect tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for a parent tag"), TagComponent->ContainsTag(verse::verse_tags_test_tag_vehicle_bike::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the base tag"), TagComponent->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(TagDucati->GetTagTypeInfo().GetInternalType().Get());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when it has been removed"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the incorrect tag when the correct tag has been removed"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsAllTags", [this]()
			{
				TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				TagComponent->AddTag(TagButterfly);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsAllTags() returns true for the correct tag"), TagComponent->ContainsAllTags({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsAllTags fail", [this]()
			{
				TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsAllTags() returns false for the correct tags"), TagComponent->ContainsAllTags({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsAnyTag", [this]()
			{
				TagComponent->AddTag(TagDucati);
				TagComponent->AddTag(TagSaab);
				TagComponent->AddTag(TagButterfly);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsAnyTag() returns true for the correct tags"), TagComponent->ContainsAnyTag({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsAnyTag 2", [this]()
			{
				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsAnyTag() returns true for the correct tags"), TagComponent->ContainsAnyTag({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsAnyTag fail", [this]()
			{
				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsAnyTag() returns false for the correct tags"), TagComponent->ContainsAnyTag({ TagButterfly->GetTagTypeInfo().GetInternalType().Get() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});

			It("ContainsAnyTag fail 2", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsAnyTag() returns false for the correct tags"), TagComponent->ContainsAnyTag({ TagDucati->GetTagTypeInfo().GetInternalType().Get(), TagSaab->GetTagTypeInfo().GetInternalType().Get(), TagButterfly->GetTagTypeInfo().GetInternalType().Get() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});
		}); // has_tags interface

		Describe("Native API", [this]()
		{
			It("AddTags", [this]()
			{
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when no tags are added"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				FVerseTagTypeInfoContainer TagInfoContainer;
				TagInfoContainer.AddTag(TagDucati->GetTagTypeInfo());
				TagInfoContainer.AddTag(TagSaab->GetTagTypeInfo());
				TagComponent->AddTags(TagInfoContainer);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(verse::verse_tags_test_tag_vehicle_bike::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with a parent tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when RemoveAllTags is invoked with an unrelated parent tag type"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_EQUAL(TEXT("Test that ContainsTag() returns true for the correct tag when added back again"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });

				TagComponent->RemoveAllTags(verse::tag::StaticClass());
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_NOT_EQUAL(TEXT("Test that ContainsTag() returns false for the correct tag when RemoveAllTags is invoked with the base tag type"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
			});
		}); // Native API

		Describe("read_tags and write_tags", [this]()
		{
			It("Dispatch through the split interfaces reaches the component", [this]()
			{
				TInterfaceInstance<verse::has_tags> HasTags{TNonNullPtr<UObject>(TagComponent)};
				TInterfaceInstance<verse::read_tags> ReadTags = HasTags;
				TInterfaceInstance<verse::write_tags> WriteTags = HasTags;

				ENTITY_TEST_FALSE(TEXT("ContainsTag through read_tags is false before any tag is added"), ReadTagsContainsTag(ReadTags, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());

				TOptional<FVerseTagKey> Key = WriteTagsAddTag(WriteTags, TagDucati);
				ENTITY_TEST_TRUE(TEXT("AddTag through write_tags completes"), Key.IsSet());
				ENTITY_TEST_EQUAL(TEXT("The component holds the tag added through write_tags"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_TRUE(TEXT("ContainsTag through read_tags sees the tag"), ReadTagsContainsTag(ReadTags, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				ENTITY_TEST_TRUE(TEXT("ContainsTag through read_tags sees the parent tag type"), ReadTagsContainsTag(ReadTags, verse::verse_tags_test_tag_vehicle_bike::StaticClass()).IsSet());
				ENTITY_TEST_FALSE(TEXT("ContainsTag through read_tags does not report an unrelated tag"), ReadTagsContainsTag(ReadTags, TagSaab->GetTagTypeInfo().GetInternalType().Get()).IsSet());

				if (Key.IsSet())
				{
					ENTITY_TEST_TRUE(TEXT("RemoveTag through write_tags succeeds"), WriteTagsRemoveTag(WriteTags, *Key).IsSet());
					ENTITY_TEST_NOT_EQUAL(TEXT("The component no longer holds the tag removed through write_tags"), TagComponent->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
					ENTITY_TEST_FALSE(TEXT("RemoveTag through write_tags fails for an already removed key"), WriteTagsRemoveTag(WriteTags, *Key).IsSet());
				}
			});

			It("Dispatch through the split interfaces reaches an entity", [this]()
			{
				TInterfaceInstance<verse::has_tags> HasTags{TNonNullPtr<UObject>(A)};
				TInterfaceInstance<verse::read_tags> ReadTags = HasTags;
				TInterfaceInstance<verse::write_tags> WriteTags = HasTags;

				ENTITY_TEST_FALSE(TEXT("ContainsTag through read_tags is false before any tag is added to the entity"), ReadTagsContainsTag(ReadTags, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				ENTITY_TEST_TRUE(TEXT("AddTag through write_tags completes on the entity"), WriteTagsAddTag(WriteTags, TagDucati).IsSet());
				ENTITY_TEST_EQUAL(TEXT("The entity holds the tag added through write_tags"), A->ContainsTag(TagDucati->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				ENTITY_TEST_TRUE(TEXT("ContainsTag through read_tags sees the entity's tag"), ReadTagsContainsTag(ReadTags, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
			});

			It("AsReadOnly hides the owner and forwards queries", [this]()
			{
				TInterfaceInstance<verse::has_tags> HasTags{TNonNullPtr<UObject>(TagComponent)};
				TInterfaceInstance<verse::read_tags> ReadOnly = verse::Tags::AsReadOnly(HasTags);
				UObject* ReadOnlyObject = ReadOnly.GetObject().Get();

				ENTITY_TEST_NOT_EQUAL(TEXT("The read-only object is not the component"), ReadOnlyObject, static_cast<UObject*>(TagComponent));
				ENTITY_TEST_NULL(TEXT("The read-only object is not a component"), Cast<verse::component>(ReadOnlyObject));
				ENTITY_TEST_TRUE(TEXT("The read-only object implements read_tags"), ImplementsVerseInterface(ReadOnlyObject, verse::read_tags::StaticClassType::StaticClass()));
				ENTITY_TEST_FALSE(TEXT("The read-only object does not implement write_tags"), ImplementsVerseInterface(ReadOnlyObject, verse::write_tags::StaticClassType::StaticClass()));
				ENTITY_TEST_FALSE(TEXT("The read-only object does not implement has_tags"), ImplementsVerseInterface(ReadOnlyObject, verse::has_tags::StaticClassType::StaticClass()));

				ENTITY_TEST_FALSE(TEXT("The read-only object reports no tag before one is added"), ReadTagsContainsTag(ReadOnly, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				TagComponent->AddTag(TagDucati);
				ENTITY_TEST_TRUE(TEXT("The read-only object sees a tag added to the component afterwards"), ReadTagsContainsTag(ReadOnly, TagDucati->GetTagTypeInfo().GetInternalType().Get()).IsSet());
				ENTITY_TEST_FALSE(TEXT("The read-only object does not report an unrelated tag"), ReadTagsContainsTag(ReadOnly, TagSaab->GetTagTypeInfo().GetInternalType().Get()).IsSet());
			});

			It("AsWriteOnly hides the owner and forwards mutations", [this]()
			{
				TInterfaceInstance<verse::has_tags> HasTags{TNonNullPtr<UObject>(TagComponent)};
				TInterfaceInstance<verse::write_tags> WriteOnly = verse::Tags::AsWriteOnly(HasTags);
				UObject* WriteOnlyObject = WriteOnly.GetObject().Get();

				ENTITY_TEST_NOT_EQUAL(TEXT("The write-only object is not the component"), WriteOnlyObject, static_cast<UObject*>(TagComponent));
				ENTITY_TEST_NULL(TEXT("The write-only object is not a component"), Cast<verse::component>(WriteOnlyObject));
				ENTITY_TEST_TRUE(TEXT("The write-only object implements write_tags"), ImplementsVerseInterface(WriteOnlyObject, verse::write_tags::StaticClassType::StaticClass()));
				ENTITY_TEST_FALSE(TEXT("The write-only object does not implement read_tags"), ImplementsVerseInterface(WriteOnlyObject, verse::read_tags::StaticClassType::StaticClass()));
				ENTITY_TEST_FALSE(TEXT("The write-only object does not implement has_tags"), ImplementsVerseInterface(WriteOnlyObject, verse::has_tags::StaticClassType::StaticClass()));

				TOptional<FVerseTagKey> Key = WriteTagsAddTag(WriteOnly, TagSaab);
				ENTITY_TEST_TRUE(TEXT("AddTag through the write-only object completes"), Key.IsSet());
				ENTITY_TEST_EQUAL(TEXT("AddTag through the write-only object lands on the component"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				if (Key.IsSet())
				{
					ENTITY_TEST_TRUE(TEXT("RemoveTag through the write-only object succeeds"), WriteTagsRemoveTag(WriteOnly, *Key).IsSet());
					ENTITY_TEST_NOT_EQUAL(TEXT("RemoveTag through the write-only object removes the component's tag"), TagComponent->ContainsTag(TagSaab->GetTagTypeInfo().GetInternalType().Get()), TOptional<EVerseTrue>{ EVerseTrue::Value });
				}
			});

			It("AsReadOnly on an entity hides the entity", [this]()
			{
				TInterfaceInstance<verse::has_tags> HasTags{TNonNullPtr<UObject>(A)};
				TInterfaceInstance<verse::read_tags> ReadOnly = verse::Tags::AsReadOnly(HasTags);
				UObject* ReadOnlyObject = ReadOnly.GetObject().Get();

				ENTITY_TEST_NULL(TEXT("The read-only object is not an entity"), Cast<verse::entity>(ReadOnlyObject));
				ENTITY_TEST_FALSE(TEXT("The read-only object does not implement has_tags"), ImplementsVerseInterface(ReadOnlyObject, verse::has_tags::StaticClassType::StaticClass()));

				FVerseTagKey OutKey;
				A->AddTag(TagHuman, OutKey);
				ENTITY_TEST_TRUE(TEXT("The read-only object sees a tag added to the entity afterwards"), ReadTagsContainsTag(ReadOnly, TagHuman->GetTagTypeInfo().GetInternalType().Get()).IsSet());
			});
		}); // read_tags and write_tags

	} // FTagComponentTestFixture
} // FTagComponentTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
