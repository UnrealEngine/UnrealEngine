// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER

#include "Entity.h"
#include "EntityTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "SceneGraphMass/SceneGraphTestFixtures.h"

/**
 * The lookups of an entity that take its pending operations into account give the same answers whether they follow the links
 * between the pending component operations or visit every pending operation. The same tests run in two groups against the same expectations:
 * LegacyLookup with Entity.UseComponentOperationLinks off, and LinkedLookup with it on. Each group pins the variable with a temporary
 * entry before every test and removes it after, so the tests that run next see the variable as it was.
 * The pending operations are queued on a simulating parent by a component of its own, from its OnBeginSimulation, with other operations
 * between the component operations, so a lookup that loses its place in the queue returns the wrong component.
 */
namespace ComponentOperationLinksTests
{

using namespace SceneGraphTestFixtures;

const TCHAR* const UseComponentOperationLinksName = TEXT("Entity.UseComponentOperationLinks");

/** The parent a test queues operations on, and what it held before the test touched it. */
struct FParentContext
{
	verse::entity* Parent = nullptr;
	/** The component whose OnBeginSimulation queues the test's operations. */
	verse::lambda_test_component* Hook = nullptr;
	const TCHAR* LookupName = TEXT("");
	/** The components the fixture gave the parent. */
	TArray<verse::component*> FixtureComponents;
};

/** An entity simulating under the fixture's root. Returns nullptr, after reporting, when it could not be brought there. */
verse::entity* CreateSimulatingEntity(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture)
{
	verse::entity* Entity = Fixture.CreateDetachedChild(Test);
	if (!Entity || !Fixture.RootEntity->AddEntitiesNative({ Entity }))
	{
		Test.AddError(TEXT("Failed to add an entity to the scene"));
		return nullptr;
	}

	// The fixture's world may not have begun play: the entity then stops at the scene, and its simulation is started by hand
	if (FEntityAutomationAccess::GetNotificationState(Entity) == EEntityNotificationState::AddedToScene)
	{
		FEntityAutomationAccess::NotifyBeginSimulation(Entity);
	}
	if (FEntityAutomationAccess::GetNotificationState(Entity) != EEntityNotificationState::BeganSimulation)
	{
		Test.AddError(TEXT("The entity is not simulating"));
		return nullptr;
	}
	return Entity;
}

verse::entity* ConstructChild(verse::entity* Parent)
{
	return FEntityAutomationAccess::ConstructEntity(Parent, TSubclassOf<verse::entity>(verse::entity::StaticClass()));
}

/** Whether Components holds exactly the fixture's components of the parent, the hook and the expected components, in any order. */
bool HoldsExactly(const TArray<TNonNullPtr<verse::component>>& Components, const FParentContext& Context, const TConstArrayView<verse::component*> ExpectedComponents)
{
	TArray<verse::component*> AllExpectedComponents = Context.FixtureComponents;
	AllExpectedComponents.Add(Context.Hook);
	AllExpectedComponents.Append(ExpectedComponents);
	if (Components.Num() != AllExpectedComponents.Num())
	{
		return false;
	}
	for (verse::component* ExpectedComponent : AllExpectedComponents)
	{
		const bool bFound = Components.ContainsByPredicate([ExpectedComponent](const TNonNullPtr<verse::component>& Component)
		{
			return static_cast<verse::component*>(Component) == ExpectedComponent;
		});
		if (!bFound)
		{
			return false;
		}
	}
	return true;
}

/**
 * Brings a parent to the simulating state under a new fixture, then adds to it a lambda_test_component whose OnBeginSimulation runs QueueAndCheck,
 * so everything QueueAndCheck adds to or removes from the parent is queued, and flushed once it returns.
 * PrepareParent runs on the simulating parent ahead of the hook, outside any queue. CheckFlushed runs once the queue is flushed.
 * Runs once, under the lookup the test's group pinned.
 */
template <typename PrepareParentType, typename QueueAndCheckType, typename CheckFlushedType>
void RunWithPinnedLookup(FAutomationTestBase& Test, PrepareParentType PrepareParent, QueueAndCheckType QueueAndCheck, CheckFlushedType CheckFlushed)
{
	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(Test))
	{
		return;
	}

	const IConsoleVariable* const LinksVariable = IConsoleManager::Get().FindConsoleVariable(UseComponentOperationLinksName);
	FParentContext Context;
	Context.LookupName = (LinksVariable && LinksVariable->GetBool()) ? TEXT("linked lookup") : TEXT("legacy lookup");
	Context.Parent = CreateSimulatingEntity(Test, Fixture);
	if (!Context.Parent)
	{
		return;
	}
	TArray<TNonNullPtr<verse::component>> FixtureComponents;
	Context.Parent->GetComponents(FixtureComponents, EEntityIterationFlags::None);
	for (verse::component* FixtureComponent : FixtureComponents)
	{
		Context.FixtureComponents.Add(FixtureComponent);
	}

	PrepareParent(Context);

	Context.Hook = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Context.Parent);
	bool bHookRan = false;
	Context.Hook->OnBeginSimulationFunc = [&QueueAndCheck, &bHookRan, &Context]()
	{
		bHookRan = true;
		QueueAndCheck(Context);
	};
	Test.TestTrue(FString::Printf(TEXT("%s: the hook component is added"), Context.LookupName), Context.Parent->AddComponentsNative({ Context.Hook }));
	Test.TestTrue(FString::Printf(TEXT("%s: the hook component began simulation and queued its operations"), Context.LookupName), bHookRan);

	CheckFlushed(Context);

	// The function captured this function's locals
	Context.Hook->OnBeginSimulationFunc = nullptr;
	Context.Parent->RemoveFromParentNative();
}

} // namespace ComponentOperationLinksTests

BEGIN_DEFINE_SPEC(FComponentOperationLinksSpec, "SceneGraph.Entity.ComponentOperationLinks", SceneGraphTestFixtures::WorldTestFlags)
	/** Set by PinLookup, cleared by RestoreLookup. */
	IConsoleVariable* LinksVariable = nullptr;
	/** Tags the temporary entry PinLookup adds to Entity.UseComponentOperationLinks, so RestoreLookup removes only that entry. */
	const FName PinTag = TEXT("ComponentOperationLinksSpec");

	void PinLookup(bool bUseComponentOperationLinks);
	void RestoreLookup();

	void GetComponentByTypeWithPendingOperations();
	void GetComponentsIncludesPendingOperations();
	void RemoveComponentWhileAddIsPending();
	void LookupsDuringFlush();
END_DEFINE_SPEC(FComponentOperationLinksSpec)

void FComponentOperationLinksSpec::Define()
{
	for (const bool bUseComponentOperationLinks : { false, true })
	{
		Describe(bUseComponentOperationLinks ? TEXT("LinkedLookup") : TEXT("LegacyLookup"), [this, bUseComponentOperationLinks]()
		{
			BeforeEach([this, bUseComponentOperationLinks]()
			{
				PinLookup(bUseComponentOperationLinks);
			});

			AfterEach([this]()
			{
				RestoreLookup();
			});

			It(TEXT("GetComponentByTypeWithPendingOperations"), [this]()
			{
				GetComponentByTypeWithPendingOperations();
			});

			It(TEXT("GetComponentsIncludesPendingOperations"), [this]()
			{
				GetComponentsIncludesPendingOperations();
			});

			It(TEXT("RemoveComponentWhileAddIsPending"), [this]()
			{
				RemoveComponentWhileAddIsPending();
			});

			It(TEXT("LookupsDuringFlush"), [this]()
			{
				LookupsDuringFlush();
			});
		});
	}
}

void FComponentOperationLinksSpec::PinLookup(const bool bUseComponentOperationLinks)
{
	LinksVariable = IConsoleManager::Get().FindConsoleVariable(ComponentOperationLinksTests::UseComponentOperationLinksName);
	if (!LinksVariable)
	{
		AddError(FString::Printf(TEXT("Console variable '%s' does not exist"), ComponentOperationLinksTests::UseComponentOperationLinksName));
		return;
	}

	// A temporary entry, removed again by RestoreLookup, which leaves the variable's value and priority as they were before the test.
	LinksVariable->Set(bUseComponentOperationLinks, IConsoleVariable::FSetContext(ECVF_SetByTemp, PinTag));
	TestEqual(FString::Printf(TEXT("%s takes the value the group pins"), ComponentOperationLinksTests::UseComponentOperationLinksName), LinksVariable->GetBool(), bUseComponentOperationLinks);
}

void FComponentOperationLinksSpec::RestoreLookup()
{
	if (LinksVariable)
	{
		LinksVariable->Unset(ECVF_SetByTemp, PinTag);
		LinksVariable = nullptr;
	}
}

/**
 * GetComponentByType returns the most recent pending add of the class, nothing after a pending remove of it,
 * and the serialized component when no pending component operation is about the class.
 */
void FComponentOperationLinksSpec::GetComponentByTypeWithPendingOperations()
{
	using namespace ComponentOperationLinksTests;

	verse::test_component_2* SerializedComponent = nullptr;
	verse::test_component* LastAddedComponent = nullptr;

	auto PrepareParent = [this, &SerializedComponent](const FParentContext& Context)
	{
		SerializedComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component_2>(Context.Parent);
		TestTrue(TEXT("The serialized component is added ahead of the queue"), Context.Parent->AddComponentsNative({ SerializedComponent }));
	};

	auto QueueAndCheck = [this, &SerializedComponent, &LastAddedComponent](const FParentContext& Context)
	{
		verse::entity* Parent = Context.Parent;
		const TCHAR* LookupName = Context.LookupName;
		verse::test_component* FirstComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component>(Parent);
		verse::test_component* SecondComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component>(Parent);

		// Only entity operations are pending
		TestTrue(FString::Printf(TEXT("%s: the first child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestEqual(FString::Printf(TEXT("%s: nothing pending or serialized has the class"), LookupName), Parent->GetComponentByType<verse::test_component>(), static_cast<verse::test_component*>(nullptr));
		TestEqual(FString::Printf(TEXT("%s: the serialized component is found behind pending entity operations"), LookupName), Parent->GetComponentByType<verse::test_component_2>(), SerializedComponent);
		TestEqual(FString::Printf(TEXT("%s: the hook component itself is found"), LookupName), Parent->GetComponentByType<verse::lambda_test_component>(), Context.Hook);

		TestTrue(FString::Printf(TEXT("%s: the first component add is queued"), LookupName), Parent->AddComponentsNative({ FirstComponent }));
		TestTrue(FString::Printf(TEXT("%s: the second child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestEqual(FString::Printf(TEXT("%s: a pending add is found behind a later entity operation"), LookupName), Parent->GetComponentByType<verse::test_component>(), FirstComponent);
		TestEqual(FString::Printf(TEXT("%s: a pending add of another class does not hide the serialized component"), LookupName), Parent->GetComponentByType<verse::test_component_2>(), SerializedComponent);

		TestTrue(FString::Printf(TEXT("%s: the serialized component remove is queued"), LookupName), Parent->RemoveComponentsNative({ SerializedComponent }));
		TestTrue(FString::Printf(TEXT("%s: the third child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestEqual(FString::Printf(TEXT("%s: a pending remove hides the serialized component"), LookupName), Parent->GetComponentByType<verse::test_component_2>(), static_cast<verse::test_component_2*>(nullptr));
		TestEqual(FString::Printf(TEXT("%s: a later remove of another class does not hide the pending add"), LookupName), Parent->GetComponentByType<verse::test_component>(), FirstComponent);

		TestTrue(FString::Printf(TEXT("%s: the first component remove is queued"), LookupName), Parent->RemoveComponentsNative({ FirstComponent }));
		TestTrue(FString::Printf(TEXT("%s: the fourth child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestEqual(FString::Printf(TEXT("%s: a pending remove hides the pending add before it"), LookupName), Parent->GetComponentByType<verse::test_component>(), static_cast<verse::test_component*>(nullptr));

		TestTrue(FString::Printf(TEXT("%s: the second component add is queued"), LookupName), Parent->AddComponentsNative({ SecondComponent }));
		TestEqual(FString::Printf(TEXT("%s: the most recent pending add wins"), LookupName), Parent->GetComponentByType<verse::test_component>(), SecondComponent);
		TestEqual(FString::Printf(TEXT("%s: a class nothing has is still not found"), LookupName), Parent->GetComponentByType<verse::test_prefab_component>(), static_cast<verse::test_prefab_component*>(nullptr));
		TestEqual(FString::Printf(TEXT("%s: nothing was added while the queue is pending"), LookupName), FEntityAutomationAccess::GetNumOwnedEntities(Parent), 0);

		LastAddedComponent = SecondComponent;
	};

	auto CheckFlushed = [this, &LastAddedComponent](const FParentContext& Context)
	{
		TestEqual(FString::Printf(TEXT("%s: every child is added once the queue is flushed"), Context.LookupName), FEntityAutomationAccess::GetNumOwnedEntities(Context.Parent), 4);
		TestEqual(FString::Printf(TEXT("%s: the flushed parent holds the last added component"), Context.LookupName), Context.Parent->GetComponentByType<verse::test_component>(), LastAddedComponent);
		TestEqual(FString::Printf(TEXT("%s: the flushed parent no longer holds the removed serialized component"), Context.LookupName), Context.Parent->GetComponentByType<verse::test_component_2>(), static_cast<verse::test_component_2*>(nullptr));
	};

	RunWithPinnedLookup(*this, PrepareParent, QueueAndCheck, CheckFlushed);
}

/** GetComponents applies every pending component operation, in order, when asked to include them, and only then. */
void FComponentOperationLinksSpec::GetComponentsIncludesPendingOperations()
{
	using namespace ComponentOperationLinksTests;

	verse::test_component_2* SerializedComponent = nullptr;
	verse::test_prefab_component* KeptComponent = nullptr;

	auto PrepareParent = [this, &SerializedComponent](const FParentContext& Context)
	{
		SerializedComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component_2>(Context.Parent);
		TestTrue(TEXT("The serialized component is added ahead of the queue"), Context.Parent->AddComponentsNative({ SerializedComponent }));
	};

	auto QueueAndCheck = [this, &SerializedComponent, &KeptComponent](const FParentContext& Context)
	{
		verse::entity* Parent = Context.Parent;
		const TCHAR* LookupName = Context.LookupName;
		verse::test_component* RemovedAgainComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component>(Parent);
		KeptComponent = FEntityAutomationAccess::ConstructComponent<verse::test_prefab_component>(Parent);

		TArray<TNonNullPtr<verse::component>> Components;

		TestTrue(FString::Printf(TEXT("%s: the first child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		Parent->GetComponents(Components, EEntityIterationFlags::IncludePending);
		TestTrue(FString::Printf(TEXT("%s: with only entity operations pending, the pending components are the serialized ones"), LookupName), HoldsExactly(Components, Context, { SerializedComponent }));

		TestTrue(FString::Printf(TEXT("%s: the add of the component removed again is queued"), LookupName), Parent->AddComponentsNative({ RemovedAgainComponent }));
		TestTrue(FString::Printf(TEXT("%s: the second child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestTrue(FString::Printf(TEXT("%s: the serialized component remove is queued"), LookupName), Parent->RemoveComponentsNative({ SerializedComponent }));
		TestTrue(FString::Printf(TEXT("%s: the third child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestTrue(FString::Printf(TEXT("%s: the add of the kept component is queued"), LookupName), Parent->AddComponentsNative({ KeptComponent }));
		TestTrue(FString::Printf(TEXT("%s: the fourth child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));

		Components.Reset();
		Parent->GetComponents(Components, EEntityIterationFlags::IncludePending);
		TestTrue(FString::Printf(TEXT("%s: the pending adds are included and the pending remove applied"), LookupName), HoldsExactly(Components, Context, { RemovedAgainComponent, KeptComponent }));

		TestTrue(FString::Printf(TEXT("%s: the remove of the component added earlier is queued"), LookupName), Parent->RemoveComponentsNative({ RemovedAgainComponent }));
		Components.Reset();
		Parent->GetComponents(Components, EEntityIterationFlags::IncludePending);
		TestTrue(FString::Printf(TEXT("%s: a pending remove takes out the pending add before it"), LookupName), HoldsExactly(Components, Context, { KeptComponent }));

		Components.Reset();
		Parent->GetComponents(Components, EEntityIterationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: without IncludePending, only the serialized components are returned"), LookupName), HoldsExactly(Components, Context, { SerializedComponent }));
	};

	auto CheckFlushed = [this, &KeptComponent](const FParentContext& Context)
	{
		TArray<TNonNullPtr<verse::component>> Components;
		Context.Parent->GetComponents(Components, EEntityIterationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: the flushed parent holds what the pending components said it would"), Context.LookupName), HoldsExactly(Components, Context, { KeptComponent }));
	};

	RunWithPinnedLookup(*this, PrepareParent, QueueAndCheck, CheckFlushed);
}

/** A component whose add is still pending can be removed, and the remove is queued after the add; a component neither held nor pending cannot. */
void FComponentOperationLinksSpec::RemoveComponentWhileAddIsPending()
{
	using namespace ComponentOperationLinksTests;

	auto PrepareParent = [](const FParentContext& Context)
	{
	};

	auto QueueAndCheck = [this](const FParentContext& Context)
	{
		verse::entity* Parent = Context.Parent;
		const TCHAR* LookupName = Context.LookupName;
		verse::test_component* PendingComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component>(Parent);
		verse::test_component_2* NeverAddedComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component_2>(Parent);

		TestTrue(FString::Printf(TEXT("%s: the first child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestTrue(FString::Printf(TEXT("%s: the component add is queued"), LookupName), Parent->AddComponentsNative({ PendingComponent }));
		TestTrue(FString::Printf(TEXT("%s: the second child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));
		TestTrue(FString::Printf(TEXT("%s: the third child add is queued"), LookupName), Parent->AddEntitiesNative({ ConstructChild(Parent) }));

		TestTrue(FString::Printf(TEXT("%s: removing a component whose add is pending is accepted"), LookupName), Parent->RemoveComponentsNative({ PendingComponent }));
		TestEqual(FString::Printf(TEXT("%s: the queued remove hides the pending add"), LookupName), Parent->GetComponentByType<verse::test_component>(), static_cast<verse::test_component*>(nullptr));

		TestFalse(FString::Printf(TEXT("%s: removing a component neither held nor pending is refused"), LookupName), Parent->RemoveComponentsNative({ NeverAddedComponent }));
	};

	auto CheckFlushed = [this](const FParentContext& Context)
	{
		TestEqual(FString::Printf(TEXT("%s: every child is added once the queue is flushed"), Context.LookupName), FEntityAutomationAccess::GetNumOwnedEntities(Context.Parent), 3);
		TestEqual(FString::Printf(TEXT("%s: the component added and removed in the same queue is not found on the flushed parent"), Context.LookupName), Context.Parent->GetComponentByType<verse::test_component>(), static_cast<verse::test_component*>(nullptr));

		TArray<TNonNullPtr<verse::component>> Components;
		Context.Parent->GetComponents(Components, EEntityIterationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: the flushed parent holds none of the components the queue added and removed"), Context.LookupName), HoldsExactly(Components, Context, TConstArrayView<verse::component*>()));
	};

	RunWithPinnedLookup(*this, PrepareParent, QueueAndCheck, CheckFlushed);
}

/**
 * Lookups made while the queue is being flushed, from queued lambda operations: the operations before the current one have run,
 * so the lookups must skip them. The queue is: add, lambda, remove, lambda.
 * The first lambda runs with only the remove pending, the last component operation queued, which a lookup must still visit.
 * The second lambda runs once every component operation has run, then adds a component of the class just removed, which a lookup must
 * find even though the remove of the class is still in the queue, behind the current operation.
 */
void FComponentOperationLinksSpec::LookupsDuringFlush()
{
	using namespace ComponentOperationLinksTests;

	/** What a queued lambda saw on the parent when the flush ran it. */
	struct FLambdaObservation
	{
		bool bRan = false;
		bool bRanImmediately = false;
		verse::component* FoundComponent = nullptr;
		verse::component* FoundRemovedClassComponent = nullptr;
		verse::component* FoundMissComponent = nullptr;
		TArray<TNonNullPtr<verse::component>> PendingComponents;
	};
	FLambdaObservation BeforeRemoveObservation;
	FLambdaObservation AfterRemoveObservation;
	verse::component* FoundAfterAddDuringFlush = nullptr;
	TArray<TNonNullPtr<verse::component>> PendingComponentsAfterAddDuringFlush;

	verse::test_component_2* SerializedComponent = nullptr;
	verse::test_component* AddedComponent = nullptr;
	verse::test_component_2* AddedDuringFlushComponent = nullptr;

	auto PrepareParent = [this, &SerializedComponent](const FParentContext& Context)
	{
		SerializedComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component_2>(Context.Parent);
		TestTrue(TEXT("The serialized component is added ahead of the queue"), Context.Parent->AddComponentsNative({ SerializedComponent }));
	};

	auto QueueAndCheck = [this, &BeforeRemoveObservation, &AfterRemoveObservation, &FoundAfterAddDuringFlush, &PendingComponentsAfterAddDuringFlush, &SerializedComponent, &AddedComponent, &AddedDuringFlushComponent](const FParentContext& Context)
	{
		verse::entity* Parent = Context.Parent;
		const TCHAR* LookupName = Context.LookupName;
		BeforeRemoveObservation = FLambdaObservation();
		AfterRemoveObservation = FLambdaObservation();
		FoundAfterAddDuringFlush = nullptr;
		PendingComponentsAfterAddDuringFlush.Reset();
		AddedComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component>(Parent);
		AddedDuringFlushComponent = nullptr;

		auto Observe = [](verse::entity* Entity, const bool bRanImmediately, FLambdaObservation& OutObservation)
		{
			OutObservation.bRan = true;
			OutObservation.bRanImmediately = bRanImmediately;
			OutObservation.FoundComponent = Entity->GetComponentByType<verse::test_component>();
			OutObservation.FoundRemovedClassComponent = Entity->GetComponentByType<verse::test_component_2>();
			OutObservation.FoundMissComponent = Entity->GetComponentByType<verse::test_prefab_component>();
			Entity->GetComponents(OutObservation.PendingComponents, EEntityIterationFlags::IncludePending);
		};

		TestTrue(FString::Printf(TEXT("%s: the component add is queued"), LookupName), Parent->AddComponentsNative({ AddedComponent }));
		Parent->RunOrPendOperation([Observe, &BeforeRemoveObservation](TNotNull<verse::entity*> Entity, const bool bRanImmediately)
		{
			Observe(Entity, bRanImmediately, BeforeRemoveObservation);
		});
		TestTrue(FString::Printf(TEXT("%s: the serialized component remove is queued"), LookupName), Parent->RemoveComponentsNative({ SerializedComponent }));
		Parent->RunOrPendOperation([Observe, &AfterRemoveObservation, &FoundAfterAddDuringFlush, &PendingComponentsAfterAddDuringFlush, &AddedDuringFlushComponent](TNotNull<verse::entity*> Entity, const bool bRanImmediately)
		{
			Observe(Entity, bRanImmediately, AfterRemoveObservation);
			// Constructed only now: an entity refuses to construct a second component of a class it holds, and the remove of the class has just run
			AddedDuringFlushComponent = FEntityAutomationAccess::ConstructComponent<verse::test_component_2>(Entity);
			if (!AddedDuringFlushComponent)
			{
				return;
			}
			Entity->AddComponentsNative({ AddedDuringFlushComponent });
			FoundAfterAddDuringFlush = Entity->GetComponentByType<verse::test_component_2>();
			Entity->GetComponents(PendingComponentsAfterAddDuringFlush, EEntityIterationFlags::IncludePending);
		});
		TestFalse(FString::Printf(TEXT("%s: no queued lambda ran while the queue is pending"), LookupName), BeforeRemoveObservation.bRan || AfterRemoveObservation.bRan);
	};

	auto CheckFlushed = [this, &BeforeRemoveObservation, &AfterRemoveObservation, &FoundAfterAddDuringFlush, &PendingComponentsAfterAddDuringFlush, &AddedComponent, &AddedDuringFlushComponent](const FParentContext& Context)
	{
		const TCHAR* LookupName = Context.LookupName;
		if (!TestNotNull(FString::Printf(TEXT("%s: the component added during the flush is constructed once its class is removed"), LookupName), AddedDuringFlushComponent))
		{
			return;
		}
		TestTrue(FString::Printf(TEXT("%s: both lambdas ran during the flush"), LookupName), BeforeRemoveObservation.bRan && AfterRemoveObservation.bRan
			&& !BeforeRemoveObservation.bRanImmediately && !AfterRemoveObservation.bRanImmediately);

		// The add has run, and the remove, the last component operation queued, is the next to run
		TestEqual(FString::Printf(TEXT("%s: ahead of the remove, the component whose add has run is found"), LookupName), BeforeRemoveObservation.FoundComponent, static_cast<verse::component*>(AddedComponent));
		TestEqual(FString::Printf(TEXT("%s: ahead of the remove, the pending remove hides the serialized component"), LookupName), BeforeRemoveObservation.FoundRemovedClassComponent, static_cast<verse::component*>(nullptr));
		TestEqual(FString::Printf(TEXT("%s: ahead of the remove, a class nothing has is not found"), LookupName), BeforeRemoveObservation.FoundMissComponent, static_cast<verse::component*>(nullptr));
		TestTrue(FString::Printf(TEXT("%s: ahead of the remove, the pending components apply the remove"), LookupName), HoldsExactly(BeforeRemoveObservation.PendingComponents, Context, { AddedComponent }));

		// Every component operation has run
		TestEqual(FString::Printf(TEXT("%s: after the remove, the added component is found"), LookupName), AfterRemoveObservation.FoundComponent, static_cast<verse::component*>(AddedComponent));
		TestEqual(FString::Printf(TEXT("%s: after the remove, the removed component is not found"), LookupName), AfterRemoveObservation.FoundRemovedClassComponent, static_cast<verse::component*>(nullptr));
		TestEqual(FString::Printf(TEXT("%s: after the remove, a class nothing has is not found"), LookupName), AfterRemoveObservation.FoundMissComponent, static_cast<verse::component*>(nullptr));
		TestTrue(FString::Printf(TEXT("%s: after the remove, the pending components are the held ones"), LookupName), HoldsExactly(AfterRemoveObservation.PendingComponents, Context, { AddedComponent }));

		// The remove of the class already ran, and must not hide the component added after it
		TestEqual(FString::Printf(TEXT("%s: a component added during the flush is found despite the remove of its class that already ran"), LookupName), FoundAfterAddDuringFlush, static_cast<verse::component*>(AddedDuringFlushComponent));
		TestTrue(FString::Printf(TEXT("%s: a component added during the flush is among the pending components"), LookupName), HoldsExactly(PendingComponentsAfterAddDuringFlush, Context, { AddedComponent, AddedDuringFlushComponent }));

		TArray<TNonNullPtr<verse::component>> Components;
		Context.Parent->GetComponents(Components, EEntityIterationFlags::None);
		TestTrue(FString::Printf(TEXT("%s: the flushed parent holds the added components"), LookupName), HoldsExactly(Components, Context, { AddedComponent, AddedDuringFlushComponent }));
	};

	RunWithPinnedLookup(*this, PrepareParent, QueueAndCheck, CheckFlushed);
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER
