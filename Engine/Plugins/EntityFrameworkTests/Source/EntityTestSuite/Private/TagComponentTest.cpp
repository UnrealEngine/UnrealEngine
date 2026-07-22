// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "SimulationEntity.h"
#include "TagComponent.h"
#include "TagComponentTestUtil.h"

#define LOCTEXT_NAMESPACE "TagComponentTest"

#if WITH_AUTOMATION_WORKER

namespace FTagComponentTest
{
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

	} // FTagComponentTestFixture
} // FTagComponentTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
