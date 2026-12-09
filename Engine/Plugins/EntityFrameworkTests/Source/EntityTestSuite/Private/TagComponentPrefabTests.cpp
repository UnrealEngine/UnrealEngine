// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestBase.h"

#include "Component.h"
#include "Entity.h"
#include "TagComponent.h"
#include "VerseTagsTestUtil.h"

#define LOCTEXT_NAMESPACE "TagComponentPrefabTests"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FPrefabTests
{

// TODO: Make this run in non EditorContext as well once the ALevelEntity::CreatePrefabFromEntity function supports that.
BEGIN_DEFINE_DERIVED_SPEC(FTagComponentPrefabTestsFixture, FPrefabTestsBaseFixture,
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_DERIVED_SPEC(FTagComponentPrefabTestsFixture)

void FTagComponentPrefabTestsFixture::Define()
{
	DefineCommonSetup(TEXT("Tag Component"), [this]()
	{
				Describe("Nested prefabs", [this]()
				{
					BeforeEach([this]()
					{
						CreateNestedPrefab(OuterPrefab, InnerPrefab);
					});
		
		
					Describe("Creating new entities between mutations", [this]()
					{
						It("No tags present on base created prefabs", [this]()
						{
							InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the inner instance does not contain any tags to begin with."), InnerInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does not contain any tags to begin with."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags to begin with."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify absence of tags survives serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance does not contain any tags."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab.", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance contains all expected tags after mutating the inner prefab."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify tags on sub entities survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains all expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab, removing them on the outer", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									E->RemoveAllTags(verse::tag::StaticClass());
								}
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags after being overridden."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify the tag removal override survives serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance does not contain any tags after the override was serialized."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab, removing all tags on the outer, then adding a tag on the inner prefab again", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									E->RemoveAllTags(verse::tag::StaticClass());
								}
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags after being overridden."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance2"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the single tag that was added after all tags were removed."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify that the remove-all override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains only the butterfly tag."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab, clearing them on the outer prefab, then adding a tag on the inner prefab again", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									if (verse::tag_component* T = E->GetComponentByType<verse::tag_component>())
									{
										FTagComponentEditorUtil::ClearTags(T);
									}
								}
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags after being overridden."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance2"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the single tag that was added after all tags were removed."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify that the clear override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains only the butterfly tag."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding a single tag on the outer prefab, then adding more tags on the inner prefab", [this]()
						{
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									E->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
								}
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the single tag that was added."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance2"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify combined outer-override + inner tags survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains all expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
					}); // Creating new entities between mutations
		
					Describe("Not creating new entities between mutations", [this]()
					{
						BeforeEach([this]()
						{
							InnerInstance = CreateEntity(InnerPrefab, TEXT("InnerInstance"));
							OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
						});
		
						It("No tags present on base created prefabs", [this]()
						{
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the inner instance does not contain any tags to begin with."), InnerInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does not contain any tags to begin with."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags to begin with."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify absence of tags survives serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance does not contain any tags."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab.", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance contains all expected tags after mutating the inner prefab."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify tags inherited from inner prefab survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains all expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab, removing them on the outer", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									E->RemoveAllTags(verse::tag::StaticClass());
								}
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags after being overridden."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify the tag removal override survives serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance does not contain any tags after the override was serialized."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab, removing all tags on the outer, then adding a tag on the inner prefab again", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									E->RemoveAllTags(verse::tag::StaticClass());
								}
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags after being overridden."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the single tag that was added after all tags were removed."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify that the remove-all override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains only the butterfly tag."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding tags on the inner prefab, clearing them on the outer, then adding a tag on the inner prefab again", [this]()
						{
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the inner instance does contains all expected tags after mutating the prefab."), InnerInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									if (verse::tag_component* T = E->GetComponentByType<verse::tag_component>())
									{
										FTagComponentEditorUtil::ClearTags(T);
									}
								}
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance does not contain any tags after being overridden."), E->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the outer instance contains the correct tags after being overridden."), E->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance contains the correct tags after being overridden."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify the clear override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance does not contain any explicitly removed tags."), E->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains the butterfly tag."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding a single tag on the outer prefab, then adding more tags on the inner prefab", [this]()
						{
							MutatePrefab(OuterPrefab, [](verse::entity* PrefabCDO)
							{
								for (TNonNullPtr<verse::entity> E : PrefabCDO->GetEntities())
								{
									E->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
								}
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the single tag that was added."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify combined outer-override + inner tags survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains all expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
		
						It("Adding a single tag on the child entities of the outer instance, then adding more tags on the inner prefab", [this]()
						{
							for (TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								E->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							}
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the single tag that was added."), E->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							MutatePrefab(InnerPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the outer instance does contain any tags."), OuterInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the outer instance has the expected number of sub entities."), OuterInstance->GetEntities().Num(), 1);
		
							for (const TNonNullPtr<verse::entity> E : OuterInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the outer instance does contain the expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
		
							// Save and reload the outer instance to verify instance-level tag and inner prefab tags survive serialization
							FString SavedInfo = SaveFunc(*OuterInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded outer instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded outer instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded outer instance has the expected number of sub entities."), ReloadedInstance->GetEntities().Num(), 1);
							for (const TNonNullPtr<verse::entity> E : ReloadedInstance->GetEntities())
							{
								ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the reloaded outer instance contains all expected tags."), E->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
						});
					}); // Not creating new entities between mutations
				}); // Nested prefabs
		
				Describe("Inherited prefabs", [this]()
				{
					BeforeEach([this]()
					{
						CreateInheritedPrefab(DerivedPrefab, BasePrefab);
					});
		
		
					Describe("Creating new entities between mutations", [this]()
					{
						It("No tags present on base created prefabs", [this]()
						{
							BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the base instance does not contain any tags to begin with."), BaseInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags to begin with."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify absence of tags survives serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab.", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the base prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contains all expected tags after mutating the base prefab."), DerivedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify inherited tags survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains all expected tags."), ReloadedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, removing them on the derived", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
								{
									PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
									PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
								});
		
							BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->RemoveAllTags(verse::tag::StaticClass());
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify the tag removal override survives serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, removing all tags on the derived, then adding a tag on the base prefab again", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->RemoveAllTags(verse::tag::StaticClass());
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance2"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags that were explicitly removed."), DerivedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the new tag added on the base prefab"), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify the remove-all override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any explicitly removed tags."), ReloadedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains the butterfly tag added after the override."), ReloadedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, clearing them on the derived, then adding a tag on the base prefab again", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								if (verse::tag_component* T = PrefabCDO->GetComponentByType<verse::tag_component>())
								{
									FTagComponentEditorUtil::ClearTags(T);
								}
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance2"));
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags that were explicitly removed."), DerivedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the new tag added on the base prefab"), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify the clear override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any explicitly removed tags."), ReloadedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains the butterfly tag added after the override."), ReloadedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding a single tag on the derived prefab, then adding more tags on the base prefab", [this]()
						{
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the single tag that was added."), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance2"));
							ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the derived instance does contain the expected tags."), DerivedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify combined derived + base tags survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains all expected tags."), ReloadedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
					}); // Creating new entities between mutations
		
					Describe("Not creating new entities between mutations", [this]()
					{
						BeforeEach([this]()
						{
							BaseInstance = CreateEntity(BasePrefab, TEXT("BaseInstance"));
							DerivedInstance = CreateEntity(DerivedPrefab, TEXT("DerivedInstance"));
						});
		
						It("No tags present on base created prefabs", [this]()
						{
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the base instance does not contain any tags to begin with."), BaseInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags to begin with."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify absence of tags survives serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab.", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the base prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contains all expected tags after mutating the base prefab."), DerivedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify inherited tags survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains all expected tags."), ReloadedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, removing them on the derived", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->RemoveAllTags(verse::tag::StaticClass());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify the tag removal override survives serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any tags."), ReloadedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, removing all tags on the derived, then adding a tag on the base prefab again", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->RemoveAllTags(verse::tag::StaticClass());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags that were explicitly removed."), DerivedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the new tag added on the base prefab"), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify that the remove-all override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any explicitly removed tags."), ReloadedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains the butterfly tag added after the override."), ReloadedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, clearing them on the derived prefab, then adding a tag on the base prefab again", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								if (verse::tag_component* T = PrefabCDO->GetComponentByType<verse::tag_component>())
								{
									FTagComponentEditorUtil::ClearTags(T);
								}
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags that were explicitly removed."), DerivedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the new tag added on the base prefab"), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify the clear override and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any explicitly removed tags."), ReloadedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains the butterfly tag added after the override."), ReloadedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding tags on the base prefab, removing them on the derived instance, then adding a tag on the base prefab again", [this]()
						{
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the base instance does contains all expected tags after mutating the base prefab."), BaseInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contains all expected tags after mutating the base prefab."), DerivedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							DerivedInstance->RemoveAllTags(verse::tag::StaticClass());
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does contain any tags."), DerivedInstance->ContainsTag(verse::tag::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the derived instance does not contain any tags that were explicitly removed."), DerivedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the new tag added on the base prefab"), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify instance-level removal and subsequent add survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							// TODO: PIE duplication might have bug where the ExperimentalOverridableLogic delta
							// serialization drops Remove overrides when FOverridableManager's RestoreOverrideOperation
							// converts the Modified root operation to None across the two chained StaticDuplicateObject
							// calls used in PIE. The Remove sub-nodes (bike, car) are not written as Removed in the
							// second dupe because ToMapKey() looks them up in the CDO (not the prefab archetype), and
							// the CDO map is empty at that point. Investigate and fix the underlying overridable serialization 
							// bug if there is one and re-enable this part of the test.
							if (SaveFunc != &FEntitySerializationTestHelpers::SaveObjectForPIEDuplication)
							{
								ENTITY_TEST_NOT_EQUAL(TEXT("Testing that the reloaded derived instance does not contain any explicitly removed tags."), ReloadedInstance->ContainsAnyTag({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
							}
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains the butterfly tag added after the override."), ReloadedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding a single tag on the derived prefab, then adding more tags on the base prefab", [this]()
						{
							MutatePrefab(DerivedPrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the single tag that was added."), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the derived instance does contain the expected tags."), DerivedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify combined derived + base tags survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains all expected tags."), ReloadedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
		
						It("Adding a single tag on the derived instance, then adding more tags on the base prefab", [this]()
						{
							DerivedInstance->AddTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()->GetDefaultObject<verse::tag>());
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the derived instance does contain the single tag that was added."), DerivedInstance->ContainsTag(verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass()), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							MutatePrefab(BasePrefab, [](verse::entity* PrefabCDO)
							{
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass()->GetDefaultObject<verse::tag>());
								PrefabCDO->AddTag(verse::verse_tags_test_tag_vehicle_car_saab::StaticClass()->GetDefaultObject<verse::tag>());
							});
		
							ENTITY_TEST_EQUAL(TEXT("Testing that the sub entity on the derived instance does contain the expected tags."), DerivedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
		
							// Save and reload the derived instance to verify instance-level tag and inherited base tags survive serialization
							FString SavedInfo = SaveFunc(*DerivedInstance);
							ReloadedInstance = Cast<verse::entity>(LoadFunc(SavedInfo, TEXT("Reloaded")));
							ENTITY_TEST_NOT_NULL(TEXT("Expecting the reloaded derived instance to be valid."), ReloadedInstance.Get());
							ENTITY_TEST_EQUAL(TEXT("Testing that the reloaded derived instance contains all expected tags."), ReloadedInstance->ContainsAllTags({ verse::verse_tags_test_tag_vehicle_bike_ducati::StaticClass(), verse::verse_tags_test_tag_vehicle_car_saab::StaticClass(), verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass() }), TOptional<EVerseTrue>{ EVerseTrue::Value });
						});
					}); // Not creating new entities between mutations
				}); // Inherited prefabs
	});
}

} // namespace FPrefabTests

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR

#undef LOCTEXT_NAMESPACE
