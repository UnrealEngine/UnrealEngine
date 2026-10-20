// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Misc/AutomationTest.h"
#include "EntityNameHelpers.h"
#include "UObject/UObjectGlobals.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "SceneGraphUtil.h"

#define LOCTEXT_NAMESPACE "EntityNameTest"

/**
 * Tests for the Entity Name Helpers for identification of Universally Unique Object Names.
 */
namespace FEntityNameTests
{
	BEGIN_DEFINE_SPEC(FEntityNameTestFixture, "SceneGraph.EditorWorkflows.EntityNameHelpers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
		UWorld* World = nullptr;
		verse::entity* ParentEntity = nullptr;
	END_DEFINE_SPEC(FEntityNameTestFixture)

	void FEntityNameTestFixture::Define()
	{
		Describe("IsUniversallyUniqueObjectName", [this]()
		{
			It("TrueNames", [this]()
				{
					const TArray<FString> Names { 
						"_0_1073741823", // bit 30 set (-1 to convert to external FName number)
						"MyEntity_0_1073741823",
						"MyEntity_a0z9_2147483646" // all bits <= 30 set (-1 to convert to external FName number)
					};

					for (const FString& NameStr : Names)
					{
						FName Name(NameStr);
						bool  Result = UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name);

						TestTrue(NameStr, Result);
					}

				});

			It("FalseNames", [this]()
				{
					const TArray<FString> Names {
						"", "None", "MyEntity", "MyEntity_a0z9_123", // bit 30 not set
						"MyEntity_a0z9_1073741822", // all bits < 30 set
						"MyEntity_abcdefghijklmnopqrstuvwxyz_1073741823", // bit 30 set, but guid too long
					};

					for (const FString& NameStr : Names)
					{
						FName Name(NameStr);
						bool  Result = UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name);

						TestFalse(NameStr, Result);
					}
				});

			It("Suffix", [this]()
				{
					const FString NameStr("MyEntity_a0z9_1073741823");

					FName Name(NameStr);
					UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult SuffixResult;
					bool Result = UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name, &SuffixResult);

					TestTrue("Result", Result);

					// Depends on FName implementation
					TestTrue("PlainName Expectation", SuffixResult.PlainName == "MyEntity_a0z9");
					TestTrue("SuffixIndex Expectation", SuffixResult.SuffixIndex == 8);
				});

			It("Generated", [this]()
			{
				static constexpr FGuid Guid("{15DEA127-ED00-4E57-9F08-4C638F209DDD}");

				const FName BaseName("MyEntity");

				FUniversallyUniqueObjectNameGenerator Generator(Guid);
				for (int32 i = 0; i < 1000; ++i)
				{
					FName Name = MakeUniversallyUniqueObjectName(nullptr, BaseName, &Generator);
					bool  Result = UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name);

					if (!TestTrue(Name.ToString(), Result))
					{
						return;
					}
				}
			});

			It("GeneratedEmptyName", [this]()
				{
					static constexpr FGuid Guid("{7D0A01C8-790A-4CB3-967F-C0C0F002811B}");

					const FName BaseName{};

					FUniversallyUniqueObjectNameGenerator Generator(Guid);
					for (int32 i = 0; i < 1000; ++i)
					{
						FName Name = MakeUniversallyUniqueObjectName(nullptr, BaseName, &Generator);
						bool  Result = UE::EntityNameHelpers::IsUniversallyUniqueObjectName(Name);

						if (!TestTrue(Name.ToString(), Result))
						{
							return;
						}
					}
				});
		});

		Describe("MakeIncrementedEntityName", [this]()
			{
				BeforeEach([this]()
					{
						UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
						UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
						TestContext = new FEntityTestHelpers::FEntityTestContext();
						World = TestContext->TestWorld;
						check(World);
						ParentEntity = NewObject<verse::entity>(World);
						check(ParentEntity);
					});

				AfterEach([this]()
					{
						FEntityTestHelpers::RemoveTedsEntityData(ParentEntity);
						ParentEntity = nullptr;
						World = nullptr;
						delete TestContext;
						TestContext = nullptr;
						UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
						UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
					});

				It("First instance under an empty parent keeps the base name (adds no suffix)", [this]()
					{
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube"));
						TestEqual(TEXT("First instance has no suffix"), Result.ToString(), FString(TEXT("Cube")));
					});

				It("Second instance gets suffix 2", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Cube")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube"));
						TestEqual(TEXT("Second instance is Cube2"), Result.ToString(), FString(TEXT("Cube2")));
					});

				It("Fills the lowest free suffix starting from suffix in passed base name when there is a gap", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Cube2")));
						ParentEntity->CreateEntityNative(FName(TEXT("Cube4")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube2"));
						TestEqual(TEXT("Gap is filled with Cube3"), Result.ToString(), FString(TEXT("Cube3")));
					});

				It("Increments correctly when called with same base name multiple times", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Cube")));
						const FName First = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube"));
						ParentEntity->CreateEntityNative(First);
						const FName Second = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube"));
						TestEqual(TEXT("First duplicate is Cube2"), First.ToString(), FString(TEXT("Cube2")));
						TestEqual(TEXT("Second duplicate is Cube3"), Second.ToString(), FString(TEXT("Cube3")));
					});

				It("Increments correctly when using DuplicateSuffixesMap", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Cube")));
						TMap<const verse::entity*, TMap<FString, TSet<int32>>> SuffixesMap;
						const FName First = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube"), &SuffixesMap);
						const FName Second = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube"), &SuffixesMap);
						TestEqual(TEXT("First batch duplicate is Cube2"), First.ToString(), FString(TEXT("Cube2")));
						TestEqual(TEXT("Second batch duplicate is Cube3"), Second.ToString(), FString(TEXT("Cube3")));
					});
			});

		Describe("GetEntityNameWithoutGuid", [this]()
			{
				It("Strips the universally-unique GUID suffix", [this]()
					{
						static constexpr FGuid Guid("{15DEA127-ED00-4E57-9F08-4C638F209DDD}");
						FUniversallyUniqueObjectNameGenerator Generator(Guid);
						const FName UuidName = MakeUniversallyUniqueObjectName(nullptr, FName(TEXT("MyEntity")), &Generator);
						const FName Result = UE::EntityNameHelpers::GetEntityNameWithoutGuid(UuidName);
						TestEqual(TEXT("GUID stripped"), Result.ToString(), FString(TEXT("MyEntity")));
					});

				It("Leaves name without GUID unchanged", [this]()
					{
						const FName Result = UE::EntityNameHelpers::GetEntityNameWithoutGuid(FName(TEXT("MyEntity")));
						TestEqual(TEXT("Name without GUID unchanged"), Result.ToString(), FString(TEXT("MyEntity")));
					});
			});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER

