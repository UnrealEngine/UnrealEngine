// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"

#define LOCTEXT_NAMESPACE "EntityTest"

#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

// The FForEachEntityHelper functions all have const and non-const overloads. For consistent testing
// the automation methods have been templated to allow the same code for both overloads.
// The following two macros help with the usage.

// Helper Macros for call simplification.
#define ENTITYTESTLAMBDA(Func) [this]() { Func(Entity_Root, Entity_A, Entity_AA, Entity_AAA, Entity_B, Entity_BB, Entity_BBB); }

#define CALLENTITYTEST(Text, Func)                                    \
	It(Text, ENTITYTESTLAMBDA(Func<verse::entity>));                  \
	It(Text " (Const)", ENTITYTESTLAMBDA(Func<const verse::entity>)); \

// Macro to use as a function parameter to access the Entity hierarchy in a templated way.
#define ENTITYTESTPARAMS \
	EntityType* Root,\
	EntityType* A,   \
	EntityType* AA,  \
	EntityType* AAA, \
	EntityType* B,   \
	EntityType* BB,  \
	EntityType* BBB  \



	// Entity hierarchy test setup
	// ---------------------------
	// Root
	//   A
	//     AA
	//       AAA
	//   B
	//     BB
	//       BBB
	BEGIN_DEFINE_SPEC(FForEachEntityHelperTestFixture, "SceneGraph.Entity.ForEachEntityHelper", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
		UWorld* World = nullptr;
		verse::entity* Entity_Root = nullptr;
		verse::entity* Entity_A = nullptr;
		verse::entity* Entity_AA = nullptr;
		verse::entity* Entity_AAA = nullptr;
		verse::entity* Entity_B = nullptr;
		verse::entity* Entity_BB = nullptr;
		verse::entity* Entity_BBB = nullptr;

		//-----------------------------------
		// ForEachEntityAndDescendants
		//-----------------------------------

		template<typename EntityType>
		void ForEachEntityAndDescendants_FindAllFromRoot(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { Root, A, AA, AAA, B, BB, BBB };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachEntityAndDescendants(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			}, true);
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachEntityAndDescendants_FindAllFromMiddle(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { A, AA, AAA };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachEntityAndDescendants(A, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			}, true);
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachEntityAndDescendants_FindAllFromLeaf_Skip(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected;
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachEntityAndDescendants(AAA, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			}, false);
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachEntityAndDescendants_FindAllFromRoot_Skip(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { A, AA, AAA, B, BB, BBB };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachEntityAndDescendants(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			}, false);
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachEntityAndDescendants_FindAllFromRoot_SkipAndReturn(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected{ Root };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachEntityAndDescendants(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return false;
			}, true);
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		//-----------------------------------
		// ForEachAncestorEntity
		//-----------------------------------

		template<typename EntityType>
		void ForEachAncestorEntity_FindAllFromLeaf(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { Root, A, AA };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachAncestorEntity(AAA, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachAncestorEntity_FindAllFromMiddle(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { Root, A };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachAncestorEntity(AA, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachAncestorEntity_FindAllFromRoot(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected;
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachAncestorEntity(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return true;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		template<typename EntityType>
		void ForEachAncestorEntity_FindAllFromLeaf_Return(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { AA };
			TSet<EntityType*> Found;
			FForEachEntityHelper::ForEachAncestorEntity(AAA, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return false;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Difference(Expected).Num(), 0);
		}

		//-----------------------------------
		// VisitDescendants
		//-----------------------------------

		template<typename EntityType>
		void VisitDescendants_StepInto_VisitAll(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { A, AA, AAA, B, BB, BBB };
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return FForEachEntityHelper::EControlFlow::StepInto;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

		template<typename EntityType>
		void VisitDescendants_StepInto_VisitLeaf(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected;
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(AAA, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return FForEachEntityHelper::EControlFlow::StepInto;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

		template<typename EntityType>
		void VisitDescendants_StepOver_VisitRoot(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { A, B };
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return FForEachEntityHelper::EControlFlow::StepOver;
				});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

		template<typename EntityType>
		void VisitDescendants_StepOver_Conditional(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { A, B, BB, BBB };
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(Root, [&Found, A](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return Entity == A ? FForEachEntityHelper::EControlFlow::StepOver : FForEachEntityHelper::EControlFlow::StepInto;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

		template<typename EntityType>
		void VisitDescendants_Stop(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { AAA };
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(AA, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return FForEachEntityHelper::EControlFlow::Stop;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

		template<typename EntityType>
		void VisitDescendants_Stop_Conditional(ENTITYTESTPARAMS)
		{
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(Root, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return Found.Num() == 3 ? FForEachEntityHelper::EControlFlow::Stop : FForEachEntityHelper::EControlFlow::StepInto;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 3);
		}

		template<typename EntityType>
		void VisitDescendants_StepOut(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { BB };
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(B, [&Found](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return FForEachEntityHelper::EControlFlow::StepOut;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

		template<typename EntityType>
		void VisitDescendants_StepOut_Conditional(ENTITYTESTPARAMS)
		{
			TSet<EntityType*> Expected = { A, AA, B, BB };
			TArray<EntityType*> Found;
			FForEachEntityHelper::VisitDescendants(Root, [&Found, AA, BB](TNotNull<EntityType*> Entity) {
				Found.Emplace(Entity);
				return (Entity == AA || Entity == BB) ? FForEachEntityHelper::EControlFlow::StepOut : FForEachEntityHelper::EControlFlow::StepInto;
			});
			ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Expected.Difference(TSet<EntityType*>(Found)).Num(), 0);
			ENTITY_TEST_EQUAL(TEXT("Element was visited multiple times."), Found.Num(), Expected.Num());
		}

	END_DEFINE_SPEC(FForEachEntityHelperTestFixture)

	void FForEachEntityHelperTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			TestContext = new FEntityTestHelpers::FEntityTestContext();
			World = TestContext->TestWorld;
			check(World);
			Entity_Root = NewObject<verse::entity>(World);
			check(Entity_Root);

			Entity_A = FEntityAutomationAccess::CreateEntity(Entity_Root);
			Entity_AA = FEntityAutomationAccess::CreateEntity(Entity_A);
			Entity_AAA = FEntityAutomationAccess::CreateEntity(Entity_AA);
			Entity_B = FEntityAutomationAccess::CreateEntity(Entity_Root);
			Entity_BB = FEntityAutomationAccess::CreateEntity(Entity_B);
			Entity_BBB = FEntityAutomationAccess::CreateEntity(Entity_BB);
		});

		AfterEach([this]()
		{
			FEntityTestHelpers::RemoveTedsEntityData(Entity_Root);
			World = nullptr;
			Entity_Root = nullptr;
			Entity_A = nullptr;
			Entity_AA = nullptr;
			Entity_AAA = nullptr;
			Entity_B = nullptr;
			Entity_BB = nullptr;
			Entity_BBB = nullptr;

			delete TestContext;
			TestContext = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("ForEachEntityAndDescendants", [this]()
		{
			CALLENTITYTEST("Finds all entities from root", ForEachEntityAndDescendants_FindAllFromRoot);
			CALLENTITYTEST("Finds all entities from middle", ForEachEntityAndDescendants_FindAllFromMiddle);
			CALLENTITYTEST("Skips the starting entity IncludeStartingEntity=false", ForEachEntityAndDescendants_FindAllFromRoot_Skip);
			CALLENTITYTEST("Finds no entities when searching from leaf with IncludeStartingEntity=false", ForEachEntityAndDescendants_FindAllFromLeaf_Skip);
			CALLENTITYTEST("Early outs when lambda returns false", ForEachEntityAndDescendants_FindAllFromRoot_SkipAndReturn);
		});

		Describe("ForEachAncestorEntity", [this]()
		{
			CALLENTITYTEST("Finds all ancestor entities from leaf", ForEachAncestorEntity_FindAllFromLeaf);
			CALLENTITYTEST("Finds all ancestor entities from middle", ForEachAncestorEntity_FindAllFromMiddle);
			CALLENTITYTEST("Finds no entities when starting from root", ForEachAncestorEntity_FindAllFromRoot);
			CALLENTITYTEST("Early outs when lambda returns false", ForEachAncestorEntity_FindAllFromLeaf_Return);
		});

		Describe("VisitDescendants", [this]()
			{
				CALLENTITYTEST("Step Into - Visit all descendant", VisitDescendants_StepInto_VisitAll);
				CALLENTITYTEST("Step Into - Visit leaf with no descendants", VisitDescendants_StepInto_VisitLeaf);
				CALLENTITYTEST("Step Over - Visit only the Root's children", VisitDescendants_StepOver_VisitRoot);
				CALLENTITYTEST("Conditional Step Over - Visit branch B, step over A", VisitDescendants_StepOver_Conditional);
				CALLENTITYTEST("Stop - Visit one element only", VisitDescendants_Stop);
				CALLENTITYTEST("Conditional Stop - Visit exactly three descendants", VisitDescendants_Stop_Conditional);
				CALLENTITYTEST("Step Out - Visit one element only", VisitDescendants_StepOut);
				CALLENTITYTEST("Conditional Step Out - Visit two levels deep", VisitDescendants_StepOut_Conditional);
			});
	}

} // FEntityTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
