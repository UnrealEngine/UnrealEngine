// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModuleInstanceComponent.generated.h"

struct FAnimNextModuleInstance;
struct FAnimNextTraitEvent;

// Declares a module instance component and implements the necessary boilerplate
#define ANIMNEXT_DECLARE_MODULE_INSTANCE_COMPONENT(ComponentType) \
	static FName StaticComponentName() { return FName(TEXT(#ComponentType)); } \
	virtual FName GetComponentName() const override { return StaticComponentName(); }

/**
 * FModuleInstanceComponent
 *
 * A module instance component is attached and owned by a module instance.
 * It persists as long as it is needed.
 */
 USTRUCT()
struct FModuleInstanceComponent
{
	GENERATED_BODY()

	FModuleInstanceComponent() = default;
	explicit FModuleInstanceComponent(FAnimNextModuleInstance& InOwnerInstance) : OwnerInstance(&InOwnerInstance) {}
	virtual ~FModuleInstanceComponent() {}

	static FName StaticComponentName() { return FName(TEXT("FModuleInstanceComponent")); }
	virtual FName GetComponentName() const { return StaticComponentName(); }

	// Returns the owning module instance this component lives on
	FAnimNextModuleInstance& GetModuleInstance() { return *OwnerInstance; }

	// Returns the owning module instance this component lives on
	const FAnimNextModuleInstance& GetModuleInstance() const { return *OwnerInstance; }

	// Called at the end of module execution for any output events to be handled, before OnEndExecution
	virtual void OnTraitEvent(FAnimNextTraitEvent& Event) {}

	// Called at end of module execution
	virtual void OnEndExecution(float InDeltaTime) {}

private:

	// The owning module instance this component lives on
	FAnimNextModuleInstance* OwnerInstance = nullptr;

	friend struct FAnimNextModuleInstance;
};
