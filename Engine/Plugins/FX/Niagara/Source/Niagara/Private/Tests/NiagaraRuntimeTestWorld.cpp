// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraRuntimeTestWorld.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameModeBase.h"
#include "Engine/World.h"
#include "Misc/CoreMisc.h"
#include "Misc/App.h"
#include "GameFramework/WorldSettings.h"
#include "NiagaraComponentPool.h"
#include "NiagaraSystem.h"
#include "NiagaraWorldManager.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"

namespace UE::Niagara::RuntimeTest
{

FNiagaraRuntimeTestWorld::FNiagaraRuntimeTestWorld(EWorldType::Type InWorldType, bool bBeginPlay)
	: WorldType(InWorldType)
{
	World = UWorld::CreateWorld(WorldType, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("NiagaraRuntimeTestWorld")));
	WeakWorld = World;
	if (World == nullptr)
	{
		return;
	}

	// Actor destruction during world cleanup looks the world up by context, so every test world gets one.
	if (GEngine)
	{
		FWorldContext& WorldContext = GEngine->CreateNewWorldContext(WorldType);
		WorldContext.SetCurrentWorld(World);
		bHasWorldContext = true;
	}

	World->GetWorldSettings()->MinUndilatedFrameTime = 0.0f;
	World->GetWorldSettings()->MaxUndilatedFrameTime = MAX_flt;

	if (bBeginPlay && WorldType == EWorldType::Game)
	{
		// A base game mode preserves subsystem, actor and world BeginPlay ordering without project gameplay.
		World->SetGameInstance(NewObject<UGameInstance>(GEngine));
		World->GetWorldSettings()->DefaultGameMode = AGameModeBase::StaticClass();
		FURL URL;
		const bool bGameModeCreated = World->SetGameMode(URL);
		check(bGameModeCreated);
		World->InitializeActorsForPlay(URL);
		World->BeginPlay();
	}
}

FNiagaraRuntimeTestWorld::~FNiagaraRuntimeTestWorld()
{
	Destroy(false);
}

FNiagaraWorldManager* FNiagaraRuntimeTestWorld::GetWorldManager() const
{
	return World ? FNiagaraWorldManager::Get(World) : nullptr;
}

UNiagaraComponentPool* FNiagaraRuntimeTestWorld::GetComponentPool() const
{
	FNiagaraWorldManager* WorldManager = GetWorldManager();
	return WorldManager ? WorldManager->GetComponentPool() : nullptr;
}

int32 FNiagaraRuntimeTestWorld::Tick(float Seconds, float StepSeconds)
{
	if (World == nullptr)
	{
		return 0;
	}

	StepSeconds = FMath::Max(StepSeconds, UE_KINDA_SMALL_NUMBER);
	const double SavedDeltaTime = FApp::GetDeltaTime();
	int32 NumTicks = 0;
	do
	{
		const float DeltaSeconds = Seconds > 0.0f ? FMath::Min(Seconds, StepSeconds) : UE_KINDA_SMALL_NUMBER;
		UEngine::AdvanceEngineSubFrame(DeltaSeconds, false);
		World->Tick(LEVELTICK_All, DeltaSeconds);
		Seconds -= DeltaSeconds;
		++NumTicks;

	} while (Seconds > 0.0f);
	FAppTime::SetDeltaTime(SavedDeltaTime);

	return NumTicks;
}

void FNiagaraRuntimeTestWorld::Destroy(bool bCollectGarbage)
{
	if (World != nullptr)
	{
		if (World->HasBegunPlay())
		{
			World->EndPlay(EEndPlayReason::Quit);
		}

		// The context is removed only after the world is destroyed, because world cleanup still destroys actors.
		World->DestroyWorld(false);
		if (bHasWorldContext && GEngine)
		{
			GEngine->DestroyWorldContext(World);
			bHasWorldContext = false;
		}
		World = nullptr;
	}

	if (bCollectGarbage)
	{
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
}

FNiagaraScopedConsoleVariable::FNiagaraScopedConsoleVariable(const TCHAR* InName, const TCHAR* InValue)
	: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
{
	if (Variable != nullptr)
	{
		OriginalValue = Variable->GetString();
		OriginalSetBy = EConsoleVariableFlags(Variable->GetFlags() & ECVF_SetByMask);
		Set(InValue);
	}
}

FNiagaraScopedConsoleVariable::~FNiagaraScopedConsoleVariable()
{
	if (Variable != nullptr)
	{
		if (OriginalSetBy == ECVF_SetByConsole)
		{
			Variable->Set(*OriginalValue, ECVF_SetByConsole);
		}
		else
		{
			Variable->Unset(ECVF_SetByConsole);
		}
	}
}

void FNiagaraScopedConsoleVariable::Set(const TCHAR* InValue)
{
	if (Variable == nullptr)
	{
		return;
	}

	// A temporary console-priority entry preserves the lower-priority history and its tags.
	Variable->Set(InValue, ECVF_SetByConsole);
}

UNiagaraSystem* CreateTransientEmptySystem(uint32 MaxPoolSize)
{
	UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UNiagaraSystem::StaticClass(), TEXT("NiagaraRuntimeTestSystem")), RF_Transient);
	System->ResetToEmptySystem();
	System->MaxPoolSize = MaxPoolSize;
	System->PoolPrimeSize = 0;
	return System;
}

UNiagaraSystem* LoadCompiledTemplateSystem(const TCHAR* ObjectPath)
{
	UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, ObjectPath);
	if (System == nullptr)
	{
		return nullptr;
	}

#if WITH_EDITORONLY_DATA
	System->WaitForCompilationComplete(true, false);
#endif
	return System->IsReadyToRun() ? System : nullptr;
}

} // namespace UE::Niagara::RuntimeTest

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
