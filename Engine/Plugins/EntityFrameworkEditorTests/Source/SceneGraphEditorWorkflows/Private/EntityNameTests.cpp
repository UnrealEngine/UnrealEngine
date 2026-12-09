// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Misc/AutomationTest.h"
#include "Containers/VersePathFwd.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "EntityNameHelpers.h"
#include "UObject/UObjectGlobals.h"
#include "Entity.h"
#include "EntityPrefab.h"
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

				It("Keeps a number the base name spells out when it is free", [this]()
					{
						TestEqual(TEXT("A trailing 1 is kept"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Thing1")).ToString(), FString(TEXT("Thing1")));
						TestEqual(TEXT("A trailing 1 after an underscore is kept"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Thing_1")).ToString(), FString(TEXT("Thing_1")));
						TestEqual(TEXT("A trailing 11 is kept"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Thing11")).ToString(), FString(TEXT("Thing11")));
						TestEqual(TEXT("A trailing 0 is kept"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Thing0")).ToString(), FString(TEXT("Thing0")));
						TestEqual(TEXT("Leading zeros are kept"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Thing01")).ToString(), FString(TEXT("Thing01")));
					});

				It("Increments by number past a zero padded name that a sibling already holds", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Thing01")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Thing01"));
						TestEqual(TEXT("Second Thing01 is Thing2"), Result.ToString(), FString(TEXT("Thing2")));
					});

				It("Increments past a spelled out 1 that a sibling already holds", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Cube1")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube1"));
						TestEqual(TEXT("Second Cube1 is Cube2"), Result.ToString(), FString(TEXT("Cube2")));
					});

				It("Counts a sibling without a number as holding 1", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Cube")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube1"));
						TestEqual(TEXT("Cube1 beside Cube is Cube2"), Result.ToString(), FString(TEXT("Cube2")));
					});

				It("Writes the 1 when incrementing from a spelled out 0", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Platform0")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Platform0"));
						TestEqual(TEXT("Second Platform0 is Platform1"), Result.ToString(), FString(TEXT("Platform1")));
					});

				It("Makes a legal Verse identifier from a base name that is not one", [this]()
					{
						TestEqual(TEXT("Spaces become underscores"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("Cube 2")).ToString(), FString(TEXT("Cube_2")));
						TestEqual(TEXT("A leading digit is prefixed"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("3DModel")).ToString(), FString(TEXT("_3DModel")));
						TestEqual(TEXT("Illegal characters are dropped"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("SM-Rock:A+")).ToString(), FString(TEXT("SMRockA")));
						TestEqual(TEXT("Nothing legal left falls back to Entity"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("!!!")).ToString(), FString(TEXT("Entity")));
						// "_123" is a legal identifier, but FName would read it as an empty name with number 123, i.e. None.
						TestEqual(TEXT("A name an FName can't hold falls back to Entity"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("123")).ToString(), FString(TEXT("Entity")));
						TestEqual(TEXT("None falls back to Entity"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("None")).ToString(), FString(TEXT("Entity")));
						TestFalse(TEXT("A name of only an underscore and digits doesn't become None"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("_1")).IsNone());
						// "01" becomes "_01", which FName keeps whole (a leading zero isn't a number), but splitting off the
						// duplicate number would leave the reserved lone "_".
						TestEqual(TEXT("A base left as a lone underscore falls back to Entity"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("01")).ToString(), FString(TEXT("Entity1")));
						TestEqual(TEXT("The duplicate number is kept on the fallback"),
							UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("007")).ToString(), FString(TEXT("Entity7")));
					});

				It("Increments a base that fell back to Entity", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("Entity")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("01"));
						TestEqual(TEXT("Second instance is Entity2, not the empty name \"_2\""), Result.ToString(), FString(TEXT("Entity2")));
					});

				It("Still increments a sanitized base name", [this]()
					{
						ParentEntity->CreateEntityNative(FName(TEXT("SMRock")));
						const FName Result = UE::EntityNameHelpers::MakeIncrementedEntityName(ParentEntity, TEXT("SM-Rock"));
						TestEqual(TEXT("Second instance is SMRock2"), Result.ToString(), FString(TEXT("SMRock2")));
					});
			});

		Describe("IsValidEntityName", [this]()
			{
				It("Accepts legal Verse identifiers", [this]()
					{
						const TCHAR* ValidNames[] = { TEXT("Cube"), TEXT("Cube2"), TEXT("_Cube"), TEXT("My_Entity") };
						for (const TCHAR* Name : ValidNames)
						{
							FText Error;
							TestTrue(*FString::Printf(TEXT("'%s' is accepted"), Name), UE::EntityNameHelpers::IsValidEntityName(Name, &Error));
							TestTrue(*FString::Printf(TEXT("'%s' gives no error"), Name), Error.IsEmpty());
						}
					});

				It("Rejects names that are not legal Verse identifiers, with a reason", [this]()
					{
						// Includes the characters that broke One File Per Entity package names.
						const TCHAR* InvalidNames[] = { TEXT(""), TEXT("_"), TEXT("1Cube"), TEXT("My Entity"), TEXT("My:Entity"), TEXT("My+Entity"),
							TEXT("My/Entity"), TEXT("My.Entity"), TEXT("My,Entity"), TEXT("My&Entity") };
						for (const TCHAR* Name : InvalidNames)
						{
							FText Error;
							TestFalse(*FString::Printf(TEXT("'%s' is rejected"), Name), UE::EntityNameHelpers::IsValidEntityName(Name, &Error));
							TestFalse(*FString::Printf(TEXT("'%s' gives a reason"), Name), Error.IsEmpty());
						}
					});

				It("Gives the same result for a full name with its universally unique suffix", [this]()
					{
						static const FGuid Guid("{15DEA127-ED00-4E57-9F08-4C638F209DDD}");
						FUniversallyUniqueObjectNameGenerator Generator(Guid);
						const FString LegalFullName = MakeUniversallyUniqueObjectName(nullptr, FName(TEXT("MyEntity")), &Generator).ToString();
						const FString IllegalFullName = MakeUniversallyUniqueObjectName(nullptr, FName(TEXT("My Entity")), &Generator).ToString();
						TestTrue(*FString::Printf(TEXT("'%s' is accepted"), *LegalFullName), UE::EntityNameHelpers::IsValidEntityName(LegalFullName));
						TestFalse(*FString::Printf(TEXT("'%s' is rejected"), *IllegalFullName), UE::EntityNameHelpers::IsValidEntityName(IllegalFullName));
					});
			});

		Describe("MakeValidEntityName", [this]()
			{
				It("Keeps a legal name, number included", [this]()
					{
						const FName Legal(TEXT("Cube"), 3);
						TestEqual(TEXT("A legal name is returned as is"), UE::EntityNameHelpers::MakeValidEntityName(Legal), Legal);
					});

				It("Makes a legal name from an illegal one", [this]()
					{
						TestEqual(TEXT("Spaces become underscores"),
							UE::EntityNameHelpers::MakeValidEntityName(FName(TEXT("My Tree"))).ToString(), FString(TEXT("My_Tree")));
						TestEqual(TEXT("Nothing legal left falls back to Entity"),
							UE::EntityNameHelpers::MakeValidEntityName(FName(TEXT("_"))).ToString(), FString(TEXT("Entity")));
						TestEqual(TEXT("Digits only fall back to Entity, as an FName can't hold \"_123\""),
							UE::EntityNameHelpers::MakeValidEntityName(FName(TEXT("123"))).ToString(), FString(TEXT("Entity")));
						TestEqual(TEXT("None falls back to Entity"),
							UE::EntityNameHelpers::MakeValidEntityName(NAME_None).ToString(), FString(TEXT("Entity")));
					});

				It("Output is always accepted by IsValidEntityName", [this]()
					{
						const TCHAR* Inputs[] = { TEXT("_"), TEXT("-"), TEXT("1"), TEXT("123"), TEXT("My Entity!"), TEXT("Group_SM-Rock 01") };
						for (const TCHAR* Input : Inputs)
						{
							const FName Result = UE::EntityNameHelpers::MakeValidEntityName(FName(Input));
							const FString Name = Result.ToString();
							// None would pass IsValidEntityName ("None" is a legal identifier), so check for it separately.
							TestFalse(*FString::Printf(TEXT("'%s' doesn't become None"), Input), Result.IsNone());
							TestTrue(*FString::Printf(TEXT("'%s' -> '%s' is accepted"), Input, *Name), UE::EntityNameHelpers::IsValidEntityName(Name));
						}
					});
			});

		Describe("Verse.EnforceIdentifierNames", [this]()
			{
				It("Restores the previous permissive naming when turned off", [this]()
					{
						IConsoleVariable* EnforceVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.EnforceIdentifierNames"));
						if (!TestNotNull(TEXT("The console variable exists"), EnforceVar))
						{
							return;
						}
						const bool bWasEnforced = EnforceVar->GetBool();
						EnforceVar->Set(false, ECVF_SetByConsole);
						ON_SCOPE_EXIT { EnforceVar->Set(bWasEnforced, ECVF_SetByConsole); };

						TestFalse(TEXT("Enforcement reports off"), UE::Core::ShouldEnforceVerseIdentifierNames());
						TestTrue(TEXT("An illegal entity name is accepted"), UE::EntityNameHelpers::IsValidEntityName(TEXT("My Entity")));
						TestEqual(TEXT("A generated name is left as is"),
							UE::EntityNameHelpers::MakeValidEntityName(FName(TEXT("My Tree"))), FName(TEXT("My Tree")));

						// The core check itself is never switched off; only the rules built on it are.
						TestFalse(TEXT("IsValidVerseIdentifier still rejects illegal names"), UE::Core::IsValidVerseIdentifier(TEXT("My Entity")));
					});
			});

		Describe("CreateEmptyPrefab", [this]()
			{
				It("Refuses a name that is not a legal Verse identifier, with a reason", [this]()
					{
						// Prefabs are Verse classes, so every way of creating one (scripts, tools, importers) gets the rule.
						const FString PrefabName = TEXT("Bad Prefab-Name");
						AddExpectedMessage(TEXT("Can't create prefab"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
						FText Error;
						UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(PrefabName, FString(TEXT("/Temp/EntityNameTests/")) / PrefabName, &Error);
						TestNull(TEXT("No prefab is created"), Prefab);
						TestFalse(TEXT("A reason is given"), Error.IsEmpty());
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

