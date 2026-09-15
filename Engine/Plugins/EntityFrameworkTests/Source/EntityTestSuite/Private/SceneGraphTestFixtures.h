// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "SimulationEntity.h"
#include "SimulationEntitySubsystem.h"
#include "Tests/AutomationCommon.h"
#include "TransformEntityComponent.h"

/** Shared pieces for the SceneGraph automation tests that need a game world without loading a map. */
namespace SceneGraphTestFixtures
{

/** Not smoke tests: those can run during engine pre-init, before UWorld::CreateWorld is safe to call. */
constexpr EAutomationTestFlags WorldTestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

/** Scoped override of a boolean console variable, restored on destruction. */
struct FScopedBoolCVar
{
	explicit FScopedBoolCVar(const TCHAR* InName, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		ensureAlwaysMsgf(Variable != nullptr, TEXT("Console variable '%s' does not exist; the scoped override would silently no-op"), InName);
		if (Variable)
		{
			bSavedValue = Variable->GetBool();
			Variable->Set(bValue, ECVF_SetByCode);
			ensureAlwaysMsgf(Variable->GetBool() == bValue, TEXT("Console variable '%s' did not take the override; it is set at a higher priority"), InName);
		}
	}

	~FScopedBoolCVar()
	{
		if (Variable)
		{
			// The override raised the variable to SetByCode priority, so the restore needs the same priority to take.
			Variable->Set(bSavedValue, ECVF_SetByCode);
		}
	}

	IConsoleVariable* Variable = nullptr;
	bool bSavedValue = false;
};

/** A minimal game world with the SceneGraph root entity, without loading a map. */
struct FSceneGraphGameWorldFixture
{
	bool Initialize(FAutomationTestBase& Test)
	{
		if (!WorldWrapper.CreateTestWorld(EWorldType::Game))
		{
			Test.AddError(TEXT("Failed to create the test world"));
			return false;
		}

		UWorld* World = WorldWrapper.GetTestWorld();
		USimulationEntitySubsystem* SimulationSubsystem = World->GetSubsystem<USimulationEntitySubsystem>();
		if (!SimulationSubsystem || !SimulationSubsystem->GetOrCreateSimulationEntityActor())
		{
			Test.AddError(TEXT("The test world has no simulation entity actor"));
			return false;
		}
		RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
		if (!RootEntity)
		{
			Test.AddError(TEXT("The test world has no root simulation entity"));
			return false;
		}
		return true;
	}

	/**
	 * Creates a detached child carrying a transform.
	 * A detached entity is uninitialized, so its components pick their presentation path at scene entry,
	 * under the console state the test has set by then.
	 */
	verse::entity* CreateDetachedChild(FAutomationTestBase& Test)
	{
		verse::entity* Child = RootEntity->CreateEntityNative<verse::entity>();
		if (!Child || !Child->RemoveFromParentNative())
		{
			Test.AddError(TEXT("Failed to create a detached child entity"));
			return nullptr;
		}
		Child->GetOrCreateComponentByType<verse::transform_component>();
		return Child;
	}

	/** CreateDetachedChild plus one component of the requested class on it. */
	template <typename TComponent>
	TComponent* CreateDetachedChildWith(FAutomationTestBase& Test, verse::entity*& OutChild)
	{
		OutChild = CreateDetachedChild(Test);
		if (!OutChild)
		{
			return nullptr;
		}
		TComponent* Component = OutChild->GetOrCreateComponentByType<TComponent>();
		if (!Component)
		{
			Test.AddError(TEXT("Failed to add the component to the detached child"));
		}
		return Component;
	}

	int32 CountActors() const
	{
		int32 Count = 0;
		for (TActorIterator<AActor> It(WorldWrapper.GetTestWorld()); It; ++It)
		{
			++Count;
		}
		return Count;
	}

	/** Every test on this fixture reads the entity's Mass state, on either light path. */
	FScopedBoolCVar EnableMassEntities{TEXT("SceneGraph.CreateMassEntity"), true};
	/**
	 * FTestWorldWrapper destroys the world context before the world.
	 * Skipping the simulation actor destroy avoids the "World has no context" log.
	 */
	FScopedBoolCVar SkipSimulationActorDestroyOnCleanup{TEXT("SceneGraph.DestroySimulationEntityActorOnWorldCleanup"), false};
	FTestWorldWrapper WorldWrapper;
	verse::simulation_entity* RootEntity = nullptr;
};

} // namespace SceneGraphTestFixtures

#endif // WITH_DEV_AUTOMATION_TESTS
