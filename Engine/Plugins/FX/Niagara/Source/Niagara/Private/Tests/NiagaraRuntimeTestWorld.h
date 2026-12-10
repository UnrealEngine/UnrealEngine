// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/EngineTypes.h"
#include "HAL/IConsoleManager.h"
#include "UObject/WeakObjectPtr.h"

class FNiagaraWorldManager;
class UNiagaraComponentPool;
class UNiagaraSystem;
class UWorld;

namespace UE::Niagara::RuntimeTest
{

/**
 * Transient world for runtime tests in the Niagara module.
 *
 * The constructor creates and initialises the world, registers a world context so engine code that looks the world up
 * by context finds it, and (optionally) begins play. Niagara creates its world manager during world initialisation, so
 * GetWorldManager() is valid from construction until Destroy(). The destructor tears the world down if the test did not.
 *
 * Tick() uses engine subframes so Niagara sees distinct frame counters without advancing the engine frame index.
 * The application delta time is restored after ticking.
 *
 * Simulation needs a renderer: tests that activate components or tick simulations must be declared NonNullRHI. Creating,
 * ticking and destroying the world itself works under -nullrhi.
 */
class FNiagaraRuntimeTestWorld
{
public:
	explicit FNiagaraRuntimeTestWorld(EWorldType::Type InWorldType = EWorldType::Game, bool bBeginPlay = true);
	~FNiagaraRuntimeTestWorld();

	FNiagaraRuntimeTestWorld(const FNiagaraRuntimeTestWorld&) = delete;
	FNiagaraRuntimeTestWorld& operator=(const FNiagaraRuntimeTestWorld&) = delete;

	/** The world, or null once Destroy() has run. */
	UWorld* GetWorld() const { return World; }

	/** The world manager Niagara created for this world, or null once Destroy() has run. */
	FNiagaraWorldManager* GetWorldManager() const;

	/** The world manager's component pool, or null once Destroy() has run. */
	UNiagaraComponentPool* GetComponentPool() const;

	/**
	 * Ticks the world in steps of at most StepSeconds until Seconds have elapsed; always ticks at least once.
	 * Returns the number of world ticks performed.
	 */
	int32 Tick(float Seconds, float StepSeconds = 1.0f / 60.0f);

	/**
	 * Destroys the world context and the world, which runs Niagara's world cleanup. With bCollectGarbage the world is also
	 * garbage collected, which finishes its destruction (and deletes the world manager). Safe to call more than once.
	 */
	void Destroy(bool bCollectGarbage = false);

	/** Weak handle that outlives Destroy(); null once the world has been garbage collected. */
	const TWeakObjectPtr<UWorld>& GetWeakWorld() const { return WeakWorld; }

private:
	UWorld* World = nullptr;
	TWeakObjectPtr<UWorld> WeakWorld;
	EWorldType::Type WorldType = EWorldType::None;
	bool bHasWorldContext = false;
};

/**
 * Overrides a console variable for the lifetime of the scope, restoring its value and set-by priority on destruction.
 * Lower-priority history is retained so scalability and device-profile updates still work after the scope.
 */
class FNiagaraScopedConsoleVariable
{
public:
	FNiagaraScopedConsoleVariable(const TCHAR* InName, const TCHAR* InValue);
	~FNiagaraScopedConsoleVariable();

	FNiagaraScopedConsoleVariable(const FNiagaraScopedConsoleVariable&) = delete;
	FNiagaraScopedConsoleVariable& operator=(const FNiagaraScopedConsoleVariable&) = delete;

	/** False when no console variable of that name exists; the scope then does nothing. */
	bool IsValid() const { return Variable != nullptr; }

	/** Writes another value; the destructor still restores the value captured at construction. */
	void Set(const TCHAR* InValue);

private:
	IConsoleVariable* Variable = nullptr;
	FString OriginalValue;
	EConsoleVariableFlags OriginalSetBy = ECVF_SetByConstructor;
};

/**
 * Creates an empty system in the transient package (no emitters, no scripts) with the given pool size. It can be used
 * as a component asset and as a component pool key, but it is never ready to run, so it does not simulate.
 * The caller marks it as garbage when finished.
 */
UNiagaraSystem* CreateTransientEmptySystem(uint32 MaxPoolSize);

/**
 * Loads a system shipped as plugin content (for example "/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst"),
 * waits for its scripts and GPU shaders to compile, and returns it only if it is ready to run. Returns null otherwise,
 * which is always the case under -nullrhi. The asset is shared: callers must restore any property they change.
 */
UNiagaraSystem* LoadCompiledTemplateSystem(const TCHAR* ObjectPath);

} // namespace UE::Niagara::RuntimeTest

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
