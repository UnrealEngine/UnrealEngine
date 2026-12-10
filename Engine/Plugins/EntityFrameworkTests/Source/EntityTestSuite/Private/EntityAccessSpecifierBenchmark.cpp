// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityTagFunctions.h"
#include "EntityTestUtils.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/VersePath.h"
#include "SimulationEntity.h"
#include "TagComponent.h"
#include "Verse/VersePathRegistry.h"
#include "VerseTagsTestUtil.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{
	// Measures the cost of entity/component iteration and tag queries with access specifier enforcement off, on with Public subobjects, and on with Scoped subobjects.
	BEGIN_DEFINE_SPEC(FEntityAccessSpecifierBenchmarkFixture, "SceneGraph.Entity.AccessSpecifierBenchmark", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::PerfFilter)

		static constexpr int32 NumRuns = 50;
		static constexpr int32 WideChildCount = 10000;
		static constexpr int32 DeepChainLength = 2000;
		static constexpr const TCHAR* GrantedModulePath = TEXT("/verse.org/EntityAccessSpecifierBenchmark");

		enum class EAccessMode : uint8
		{
			Off,
			OnPublic,
			OnScoped,
		};

		static const TCHAR* ToString(EAccessMode Mode)
		{
			switch (Mode)
			{
			case EAccessMode::Off: return TEXT("Off");
			case EAccessMode::OnPublic: return TEXT("On/Public");
			case EAccessMode::OnScoped: return TEXT("On/Scoped");
			}
			return TEXT("Unknown");
		}

		struct FTree
		{
			verse::entity* Root = nullptr;
			TArray<verse::entity*> AllEntities;
			TArray<verse::component*> AllComponents;
			int32 NumTagged = 0;
		};

		struct FTiming
		{
			double BestSeconds = 0.0;
			int32 NumElements = 0;
		};

		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		const FName RegistryPackageName = FName(TEXT("EntityAccessSpecifierBenchmarkPackage"));
		UE::Core::FWeakVersePath GrantedCallerPath;
		bool bOriginalEnforceAccessSpecifiers = false;
		verse::tag* Tag = nullptr;

		void RegisterScope()
		{
			using namespace UE::VersePathRegistry;
			using namespace UE::Core;

			FRegistryBuilder RegistryBuilder(RegistryPackageName);
			RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
			RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(GrantedModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
			FVersePathRegistry::Get().RegisterPackagePaths(RegistryBuilder);

			GrantedCallerPath = FStrongVersePath(GrantedModulePath).ToWeak();
		}

		void UnregisterScope()
		{
			UE::VersePathRegistry::FVersePathRegistry::Get().UnregisterPackagePaths(RegistryPackageName);
		}

		void AddComponents(FTree& Tree, verse::entity* Entity)
		{
			verse::component* First = NewObject<verse::lambda_test_component>();
			verse::component* Second = NewObject<verse::lambda_test_component_2>();
			Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ First, Second }));
			Tree.AllComponents.Add(First);
			Tree.AllComponents.Add(Second);
		}

		verse::entity* AddChild(FTree& Tree, verse::entity* Parent)
		{
			verse::entity* Child = FEntityAutomationAccess::CreateEntity<verse::entity>(Parent);
			check(Child);
			Tree.AllEntities.Add(Child);
			AddComponents(Tree, Child);
			// Tag every other entity so the query returns a realistic subset.
			if (Tree.AllEntities.Num() % 2 == 0)
			{
				Child->AddTag(Tag);
				Tree.AllComponents.Add(Child->GetComponentByType<verse::tag_component>());
				++Tree.NumTagged;
			}
			return Child;
		}

		FTree BuildWideTree()
		{
			FTree Tree;
			Tree.Root = NewObject<verse::entity>(TestContext->TestWorld);
			Tree.AllEntities.Add(Tree.Root);
			AddComponents(Tree, Tree.Root);
			for (int32 Index = 0; Index < WideChildCount; ++Index)
			{
				AddChild(Tree, Tree.Root);
			}
			return Tree;
		}

		FTree BuildDeepTree()
		{
			FTree Tree;
			Tree.Root = NewObject<verse::entity>(TestContext->TestWorld);
			Tree.AllEntities.Add(Tree.Root);
			AddComponents(Tree, Tree.Root);
			verse::entity* Parent = Tree.Root;
			for (int32 Index = 0; Index < DeepChainLength; ++Index)
			{
				Parent = AddChild(Tree, Parent);
			}
			return Tree;
		}

		void DestroyTree(FTree& Tree)
		{
			FEntityTestHelpers::RemoveTedsEntityData(Tree.Root);
			FEntityAutomationAccess::Shutdown(Tree.Root, TestContext->TestWorld);
		}

		void ApplyAccessMode(const FTree& Tree, EAccessMode Mode)
		{
			verse::CVarEnforceAccessSpecifiers->Set(Mode != EAccessMode::Off);

			const FVerseAccessSpecifier Specifier = Mode == EAccessMode::OnScoped
				? FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { GrantedModulePath })
				: FVerseAccessSpecifier(EVerseAccessLevel::Public);
			for (verse::entity* Entity : Tree.AllEntities)
			{
				UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Entity, Specifier);
			}
			for (verse::component* Component : Tree.AllComponents)
			{
				UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Component, Specifier);
			}
		}

		// Full tree walk through GetEntities, which is what a Verse traversal pays per node.
		int32 TraverseEntities(const FTree& Tree)
		{
			int32 NumVisited = 0;
			TArray<verse::entity*> Stack;
			TArray<TNonNullPtr<verse::entity>> Children;
			Stack.Add(Tree.Root);
			while (!Stack.IsEmpty())
			{
				verse::entity* Entity = Stack.Pop(EAllowShrinking::No);
				Children.Reset();
				Entity->GetEntities(Children, EEntityIterationFlags::IncludePending, GrantedCallerPath);
				NumVisited += Children.Num();
				for (const TNonNullPtr<verse::entity>& Child : Children)
				{
					Stack.Add(Child);
				}
			}
			return NumVisited;
		}

		int32 SweepComponents(const FTree& Tree)
		{
			int32 NumVisited = 0;
			TArray<TNonNullPtr<verse::component>> Components;
			for (verse::entity* Entity : Tree.AllEntities)
			{
				Components.Reset();
				Entity->GetComponents(Components, EEntityIterationFlags::IncludePending, GrantedCallerPath);
				NumVisited += Components.Num();
			}
			return NumVisited;
		}

		// The filtered overload with enforcement off is the native cost, so Off doubles as the unfiltered baseline.
		int32 QueryTagged(const FTree& Tree)
		{
			return verse::EntityTagFunctions::FindDescendantEntitiesWithTag(Tree.Root, verse::verse_tags_test_tag_animal_insect_butterfly::StaticClass(), GrantedCallerPath).Num();
		}

		template <typename FuncType>
		FTiming Measure(FuncType&& Func)
		{
			FTiming Timing;
			Timing.NumElements = Func();
			Timing.BestSeconds = TNumericLimits<double>::Max();
			for (int32 Run = 0; Run < NumRuns; ++Run)
			{
				const double Start = FPlatformTime::Seconds();
				const int32 NumElements = Func();
				Timing.BestSeconds = FMath::Min(Timing.BestSeconds, FPlatformTime::Seconds() - Start);
				TestEqual(TEXT("Expecting every run to visit the same number of elements."), NumElements, Timing.NumElements);
			}
			return Timing;
		}

		void Report(const TCHAR* Scenario, const TCHAR* Operation, const TMap<EAccessMode, FTiming>& Timings)
		{
			const FTiming& Baseline = Timings[EAccessMode::Off];
			FString Line = FString::Printf(TEXT("[%s] %s (%d elements):"), Scenario, Operation, Baseline.NumElements);
			for (EAccessMode Mode : { EAccessMode::Off, EAccessMode::OnPublic, EAccessMode::OnScoped })
			{
				const FTiming& Timing = Timings[Mode];
				const double Milliseconds = Timing.BestSeconds * 1000.0;
				const double NanosecondsPerElement = Timing.NumElements > 0 ? (Timing.BestSeconds * 1e9) / Timing.NumElements : 0.0;
				const double DeltaPercent = Baseline.BestSeconds > 0.0 ? ((Timing.BestSeconds / Baseline.BestSeconds) - 1.0) * 100.0 : 0.0;
				Line += FString::Printf(TEXT(" %s=%.3fms (%.0fns/elem, %+.1f%%)"), ToString(Mode), Milliseconds, NanosecondsPerElement, DeltaPercent);
				FAutomationTestFramework::Get().AddAnalyticsItemToCurrentTest(FString::Printf(TEXT("%s,%s,%s,%d,%.6f,%.1f"), Scenario, Operation, ToString(Mode), Timing.NumElements, Milliseconds, NanosecondsPerElement));
			}
			AddInfo(Line);
		}

		void RunScenario(const TCHAR* Scenario, FTree& Tree)
		{
			TMap<EAccessMode, FTiming> EntityTimings;
			TMap<EAccessMode, FTiming> ComponentTimings;
			for (EAccessMode Mode : { EAccessMode::Off, EAccessMode::OnPublic, EAccessMode::OnScoped })
			{
				ApplyAccessMode(Tree, Mode);
				EntityTimings.Add(Mode, Measure([this, &Tree]() { return TraverseEntities(Tree); }));
				ComponentTimings.Add(Mode, Measure([this, &Tree]() { return SweepComponents(Tree); }));
			}

			ENTITY_TEST_EQUAL(TEXT("Expecting the traversal to visit every non-root entity."), EntityTimings[EAccessMode::Off].NumElements, Tree.AllEntities.Num() - 1);
			ENTITY_TEST_EQUAL(TEXT("Expecting the sweep to visit every component."), ComponentTimings[EAccessMode::Off].NumElements, Tree.AllComponents.Num());

			Report(Scenario, TEXT("GetEntities"), EntityTimings);
			Report(Scenario, TEXT("GetComponents"), ComponentTimings);

			// Out of scene the tag query walks the tree; in scene it reads the simulation's tag cache and post-filters each hit against the hierarchy.
			RunTagScenario(Scenario, TEXT("FindDescendantEntitiesWithTag/traversal"), Tree);
			verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a root simulation entity in the test world."), SimulationEntity);
			if (SimulationEntity)
			{
				SimulationEntity->AddEntities({ Tree.Root });
				ENTITY_TEST_TRUE(TEXT("Expecting the tree to be in the scene."), Tree.Root->IsInScene());
				RunTagScenario(Scenario, TEXT("FindDescendantEntitiesWithTag/cache"), Tree);
				Tree.Root->RemoveFromParent();
			}
		}

		void RunTagScenario(const TCHAR* Scenario, const TCHAR* Operation, FTree& Tree)
		{
			TMap<EAccessMode, FTiming> TagTimings;
			for (EAccessMode Mode : { EAccessMode::Off, EAccessMode::OnPublic, EAccessMode::OnScoped })
			{
				ApplyAccessMode(Tree, Mode);
				TagTimings.Add(Mode, Measure([this, &Tree]() { return QueryTagged(Tree); }));
			}

			for (EAccessMode Mode : { EAccessMode::Off, EAccessMode::OnPublic, EAccessMode::OnScoped })
			{
				ENTITY_TEST_EQUAL(TEXT("Expecting the tag query to find every tagged entity."), TagTimings[Mode].NumElements, Tree.NumTagged);
			}

			Report(Scenario, Operation, TagTimings);
		}

	END_DEFINE_SPEC(FEntityAccessSpecifierBenchmarkFixture)

	void FEntityAccessSpecifierBenchmarkFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
			bOriginalEnforceAccessSpecifiers = verse::CVarEnforceAccessSpecifiers.GetValueOnAnyThread();
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>();
			Tag = NewObject<verse::verse_tags_test_tag_animal_insect_butterfly>();
			RegisterScope();
		});

		AfterEach([this]()
		{
			UnregisterScope();
			Tag = nullptr;
			TestContext.Reset();
			verse::CVarEnforceAccessSpecifiers->Set(bOriginalEnforceAccessSpecifiers);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
		});

		It("Wide tree: one root with many children", [this]()
		{
			FTree Tree = BuildWideTree();
			RunScenario(*FString::Printf(TEXT("Wide %d"), WideChildCount), Tree);
			DestroyTree(Tree);
		});

		It("Deep tree: a single long chain", [this]()
		{
			FTree Tree = BuildDeepTree();
			RunScenario(*FString::Printf(TEXT("Deep %d"), DeepChainLength), Tree);
			DestroyTree(Tree);
		});
	}
} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
