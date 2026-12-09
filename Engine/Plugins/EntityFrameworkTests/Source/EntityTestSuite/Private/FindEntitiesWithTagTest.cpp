// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entity.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "TagComponent.h"
#include "TagComponentTestUtil.h"
#include "TagQueryManagerComponent.h"
#include "Templates/NonNullSubclassOf.h"

#include "Entity.gen.h"

#define LOCTEXT_NAMESPACE "VerseTagQueryTest"

#if WITH_AUTOMATION_WORKER

namespace FVerseTagQueryTest
{
	const TCHAR* SimpleEntityTraversalCVarName = TEXT("Verse.EntityTagFunctions.UseSimpleEntityTraversal");

	// The guard's ensure reports one log error per line and only the message line matches a text expectation,
	// and it reports once per call site, so every line is suppressed rather than counted.
	static void SuppressNullTagTypeEnsure(FAutomationTestBase& Test)
	{
		Test.AddExpectedErrorPlain(TEXT("Null tag type passed in"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("Stack"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("\\[Callstack\\]"), EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);
	}

	BEGIN_DEFINE_SPEC(FTagQueryTestFixture, "SceneGraph.Entity.FindEntitiesWithTag", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		DECLARE_TAG_COMPONENT_TEST_VARIABLES();
		verse::simulation_entity* SimulationEntity = nullptr;
		verse::simulation_entity* InnerSimulationEntity = nullptr;
		verse::tag_query_manager_component* QueryManager = nullptr;
		bool bPreviousSimpleEntityTraversalCVar = false;
	END_DEFINE_SPEC(FTagQueryTestFixture)

	void FTagQueryTestFixture::Define()
	{
		Describe({ "SimpleEntityTraversal_Disabled", "SimpleEntityTraversal_Enabled" }, [this](int32 Iteration)
		{
			BeforeEach([this, Iteration]()
			{
				UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

				IConsoleVariable* SimpleEntityTraversalCVar = IConsoleManager::Get().FindConsoleVariable(SimpleEntityTraversalCVarName);
				ENTITY_TEST_NOT_NULL(TEXT("Could not find cvar for simple entity traversal"), SimpleEntityTraversalCVar);
				switch (Iteration)
				{
				case 0:
				{
					if (SimpleEntityTraversalCVar)
					{
						bPreviousSimpleEntityTraversalCVar = SimpleEntityTraversalCVar->GetBool();
						SimpleEntityTraversalCVar->Set(false);
					}
					break;
				}
				case 1:
				{
					if (SimpleEntityTraversalCVar)
					{
						bPreviousSimpleEntityTraversalCVar = SimpleEntityTraversalCVar->GetBool();
						SimpleEntityTraversalCVar->Set(true);
					}
					break;
				}
				default:
					checkf(false, TEXT("Iteration not supported"));
					break;
				}
			});

			AfterEach([this, Iteration]()
			{
				IConsoleVariable* SimpleEntityTraversalCVar = IConsoleManager::Get().FindConsoleVariable(SimpleEntityTraversalCVarName);
				ENTITY_TEST_NOT_NULL(TEXT("Could not find cvar for simple entity traversal"), SimpleEntityTraversalCVar);
				switch (Iteration)
				{
				case 0:
				{
					if (SimpleEntityTraversalCVar)
					{
						SimpleEntityTraversalCVar->Set(bPreviousSimpleEntityTraversalCVar);
					}
					break;
				}
				case 1:
				{
					if (SimpleEntityTraversalCVar)
					{
						SimpleEntityTraversalCVar->Set(bPreviousSimpleEntityTraversalCVar);
					}
					break;
				}
				default:
					checkf(false, TEXT("Iteration not supported"));
					break;
				}

				UNINITIALIZE_TAG_COMPONENT_TEST_VARIABLES();

				UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
				UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
			});

		Describe({ "EntityTagFunctions_InEditor", "EntityTagFunctions_InGame" }, [this](int32 Iteration)
		{
			BeforeEach([this, Iteration]()
			{
				switch (Iteration)
				{
				case 0:
				{
					UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
					break;
				}
				case 1:
				{
					UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
					break;
				}
				default:
					checkf(false, TEXT("Iteration not supported"));
					break;
				}

				INITIALIZE_TAG_COMPONENT_TEST_VARIABLES();
				INITIALIZE_TAGGED_ENTITY_HIERARCHY();
			});

			Describe("Uninitialized entity", [this]()
			{
				Describe("FindDescendantEntitiesWithTag", [this]()
				{
					It("Finds all descendant entities with direct tag match from root", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(Root, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), Root->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all descendant entities with direct tag match from middle", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected = { AA };
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(A, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), A->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all descendant entities with base tag type match from root", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, AAA, B, BB, BBB };
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(Root, verse::verse_tags_test_tag_animal::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), Root->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all descendant entities with base tag type match from middle", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, AAA };
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(A, verse::verse_tags_test_tag_animal::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), A->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no entities with no matches", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected;
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(Root, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), Root->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});
				});

				Describe("AccessSpecifiers", [this]()
				{
					BeforeEach([this]()
					{
						verse::CVarEnforceAccessSpecifiers->Set(true);
						UE::AccessSpecifier::SetForceEpicInternalHidden(true);
						UE::AccessSpecifier::SetOwningFieldAccessSpecifier(B, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
					});

					AfterEach([]()
					{
						verse::CVarEnforceAccessSpecifiers->Set(false);
						UE::AccessSpecifier::SetForceEpicInternalHidden(false);
					});

					It("Omits tagged descendants behind a hidden entity field for a Verse caller", [this]()
					{
						FEntityTestHelpers::FScopedVerseCaller VerseCaller;
						// The Verse native called from C++ finds no Verse caller, which is denied.
						AddExpectedMessagePlain(TEXT("does not exist in the Verse Path Registry"), EAutomationExpectedMessageFlags::Contains, 0);
						const TSet<TNonNullPtr<verse::entity>> Filtered(verse::EntityTagFunctions::FindDescendantEntitiesWithTag(Root, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass(), VerseCaller.GetPath()));
						const TSet<TNonNullPtr<verse::entity>> FromVerse(verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithTag_U(Root, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()));
						const TSet<TNonNullPtr<verse::entity>> Native(verse::EntityTagFunctions::FindDescendantEntitiesWithTag(Root, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()));

						ENTITY_TEST_TRUE(TEXT("Expected the visible tagged entity to be found"), Filtered.Contains(AA));
						ENTITY_TEST_TRUE(TEXT("Expected the tagged entity behind the hidden field to be omitted"), !Filtered.Contains(BB));
						ENTITY_TEST_TRUE(TEXT("Expected the Verse native to return nothing to a caller without a Verse path"), FromVerse.IsEmpty());
						ENTITY_TEST_TRUE(TEXT("Expected a native query to see the tagged entity behind the hidden field"), Native.Contains(BB));
					});
				});

				Describe("FindAncestorEntitiesWithTag", [this]()
				{
					It("Finds all ancestor entities with direct tag match", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected = { AA };
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindAncestorEntitiesWithTag(AAA, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), AAA->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all ancestor entities with base tag type match", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, };
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindAncestorEntitiesWithTag(AAA, verse::verse_tags_test_tag_animal::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), AAA->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no ancestor entities with no matches", [this]()
					{
						TSet<TNonNullPtr<verse::entity>> Expected;
						TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindAncestorEntitiesWithTag(AAA, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_FALSE(TEXT("Entity is not in the expected state"), AAA->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});
				});
			});

			Describe("Single simulation entity", [this]()
			{
				BeforeEach([this]()
				{
					SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
					SimulationEntity->AddEntities({ Root });
				});

				AfterEach([this]()
				{
					Root->RemoveFromParent();
					SimulationEntity = nullptr;
				});

				Describe("FindDescendantEntitiesWithTag", [this]()
				{
					It("Omits tagged entities behind a hidden entity field for a Verse caller", [this]()
					{
						FEntityTestHelpers::FScopedVerseCaller VerseCaller;
						// The Verse native called from C++ finds no Verse caller, which is denied.
						AddExpectedMessagePlain(TEXT("does not exist in the Verse Path Registry"), EAutomationExpectedMessageFlags::Contains, 0);
						verse::CVarEnforceAccessSpecifiers->Set(true);
						UE::AccessSpecifier::SetForceEpicInternalHidden(true);
						UE::AccessSpecifier::SetOwningFieldAccessSpecifier(B, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
						ON_SCOPE_EXIT
						{
							verse::CVarEnforceAccessSpecifiers->Set(false);
							UE::AccessSpecifier::SetForceEpicInternalHidden(false);
						};

						const TSet<TNonNullPtr<verse::entity>> Filtered(verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass(), VerseCaller.GetPath()));
						const TSet<TNonNullPtr<verse::entity>> FromVerse(verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithTag_U(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()));
						const TSet<TNonNullPtr<verse::entity>> Native(verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()));

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());
						ENTITY_TEST_TRUE(TEXT("Expected the visible tagged entity to be found"), Filtered.Contains(AA));
						ENTITY_TEST_TRUE(TEXT("Expected the tagged entity behind the hidden field to be omitted"), !Filtered.Contains(BB));
						ENTITY_TEST_TRUE(TEXT("Expected the Verse native to return nothing to a caller without a Verse path"), FromVerse.IsEmpty());
						ENTITY_TEST_TRUE(TEXT("Expected a native query to see the tagged entity behind the hidden field"), Native.Contains(BB));
					});

					It("Finds all entities with direct tag match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);
						
						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all entities with base tag type match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, AAA, B, BB, BBB };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no entities with unused tag", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected;
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Does not find entity when tag is removed", [this]()
					{
						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}

						AA->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());

						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { BB };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}
					});

					It("Finds no entities with a null tag type", [this]()
					{
						SuppressNullTagTypeEnsure(*this);

						const verse::castable_subtype<verse::tag> NullTagType{ verse::EDefaultConstructNativeType::UnsafeDoNotUse };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, NullTagType);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());
						ENTITY_TEST_EQUAL(TEXT("Returned collection was not empty"), Found.Num(), 0);
					});
				});
			}); // Single simulation entity

			Describe("Nested simulation entities", [this]()
			{
				BeforeEach([this]()
				{
					SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
					SimulationEntity->AddEntities({ Root });

					InnerSimulationEntity = FEntityAutomationAccess::CreateEntity<verse::simulation_entity>(AAA);
					InnerSimulationEntity->AddEntities({ OtherRoot });
				});

				AfterEach([this]()
				{
					OtherRoot->RemoveFromParent();
					InnerSimulationEntity = nullptr;

					Root->RemoveFromParent();
					SimulationEntity = nullptr;
				});

				Describe("Query from outer simulation entity", [this]()
				{
					It("Finds all entities with direct tag match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB , CC, DD};
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all entities with base tag type match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, AAA, B, BB, BBB, C, CC, CCC, D, DD, DDD };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no entities with unused tag", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected;
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Does not find entity when tag is removed", [this]()
					{
						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB, CC, DD };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}

						AA->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						CC->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());

						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { BB, DD };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(SimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), SimulationEntity->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}
					});
				});

				Describe("Query from inner simulation entity", [this]()
				{
					It("Finds all entities with direct tag match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = {CC, DD };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(InnerSimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), InnerSimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all entities with base tag type match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = {C, CC, CCC, D, DD, DDD };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(InnerSimulationEntity, verse::verse_tags_test_tag_animal::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);
						
						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), InnerSimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no entities with unused tag", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected;
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(InnerSimulationEntity, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), InnerSimulationEntity->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Does not find entity when tag is removed", [this]()
					{
						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { CC, DD };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(InnerSimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), InnerSimulationEntity->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}

						CC->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());

						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(InnerSimulationEntity, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), InnerSimulationEntity->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}
					});
				});

				Describe("Query from an entity in the outer simulation (that is not the outer simulation entity itself), that is NOT part of the entity subtree that is parenting the inner simulation", [this]()
				{
					It("Finds all entities with direct tag match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { BB };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(BB, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), BB->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all entities with base tag type match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { BB, BBB };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(BB, verse::verse_tags_test_tag_animal::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), BB->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no entities with unused tag", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected;
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(BB, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), BB->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Does not find entity when tag is removed", [this]()
					{
						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { BB };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(BB, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), BB->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}

						BB->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());

						{
							const TSet<TNonNullPtr<verse::entity>> Expected;
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(BB, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), BB->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}
					});
				});

				Describe("Query from an entity in the outer simulation (that is not the outer simulation entity itself), that IS part of the entity subtree that is parenting the inner simulation", [this]()
				{
					It("Finds all entities with direct tag match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { AA , CC, DD };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(AA, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), AA->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds all entities with base tag type match", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected = { AA, AAA, C, CC, CCC, D, DD, DDD };
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(AA, verse::verse_tags_test_tag_animal::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), AA->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Finds no entities with unused tag", [this]()
					{
						const TSet<TNonNullPtr<verse::entity>> Expected;
						const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(AA, verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
						const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

						ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), AA->IsInScene());

						ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
						ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
						ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
					});

					It("Does not find entity when tag is removed", [this]()
					{
						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { AA, CC, DD };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(AA, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), AA->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}

						CC->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());

						{
							const TSet<TNonNullPtr<verse::entity>> Expected = { AA, DD };
							const TArray<TNonNullPtr<verse::entity>> Found = verse::EntityTagFunctions::FindDescendantEntitiesWithTag(AA, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
							const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

							ENTITY_TEST_TRUE(TEXT("Entity is not in the expected state"), AA->IsInScene());

							ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
							ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
							ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
							ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
						}
					});
				});
			}); // Nested simulation entities
		}); // EntityTagFunctions InEditor/InGame

		Describe("TagQueryManagerComponent_FindEntitiesWithTag", [this]()
		{
			BeforeEach([this]()
			{
				UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
				
				INITIALIZE_TAG_COMPONENT_TEST_VARIABLES();
				INITIALIZE_TAGGED_ENTITY_HIERARCHY();

				SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
				SimulationEntity->AddEntities({ Root });
				QueryManager = verse::tag_query_manager_component::GetForEntity(SimulationEntity);
				check(QueryManager);
			});

			AfterEach([this]()
			{
				QueryManager = nullptr;
				Root->RemoveFromParent();
				SimulationEntity = nullptr;
			});

			It("Finds all entities with direct tag match", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
				const TArray<TNonNullPtr<verse::entity>> Found = QueryManager->FindEntitiesWithTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with base tag type match", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, AAA, B, BB, BBB };
				const TArray<TNonNullPtr<verse::entity>> Found = QueryManager->FindEntitiesWithTag(verse::verse_tags_test_tag_animal::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
			});

			It("Finds no entities with unused tag", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = QueryManager->FindEntitiesWithTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
			});

			It("Finds no entities with a null tag type", [this]()
			{
				SuppressNullTagTypeEnsure(*this);

				const verse::castable_subtype<verse::tag> NullTagType{ verse::EDefaultConstructNativeType::UnsafeDoNotUse };
				const TArray<TNonNullPtr<verse::entity>> Found = QueryManager->FindEntitiesWithTag(NullTagType);

				ENTITY_TEST_EQUAL(TEXT("Returned collection was not empty"), Found.Num(), 0);
			});

			It("Does not find entity when tag is removed", [this]()
			{
				{
					const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
					const TArray<TNonNullPtr<verse::entity>> Found = QueryManager->FindEntitiesWithTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
					const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

					ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
					ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
					ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
				}

				AA->RemoveAllTags(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());

				{
					const TSet<TNonNullPtr<verse::entity>> Expected = { BB };
					const TArray<TNonNullPtr<verse::entity>> Found = QueryManager->FindEntitiesWithTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass());
					const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

					ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
					ENTITY_TEST_TRUE(TEXT("Returned collection contains other elements than expected"), Expected.Includes(FoundSet));
					ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect number of elements found"), Found.Num(), Expected.Num());
				}
			});
			});
		
		}); // SimpleEntityTraversal Disabled/Enabled
	} // FTagQueryTestFixture
} // namespace FVerseTagQueryTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE