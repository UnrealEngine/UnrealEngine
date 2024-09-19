// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FAnimNextModuleInstance;

// Declares a module instance component and implements the necessary boilerplate
#define ANIMNEXT_DECLARE_MODULE_INSTANCE_COMPONENT(ComponentType) \
	static FName StaticComponentName() { return FName(TEXT(#ComponentType)); } \
	virtual FName GetComponentName() const override { return StaticComponentName(); }

namespace UE::AnimNext
{

/**
 * FModuleInstanceComponent
 *
 * A module instance component is attached and owned by a module instance.
 * It persists as long as it is needed.
 */
struct FModuleInstanceComponent
{
	explicit FModuleInstanceComponent(FAnimNextModuleInstance& InOwnerInstance) : OwnerInstance(InOwnerInstance) {}
	virtual ~FModuleInstanceComponent() {}

	static FName StaticComponentName() { return FName(TEXT("FModuleInstanceComponent")); }
	virtual FName GetComponentName() const { return StaticComponentName(); }

	// Returns the owning module instance this component lives on
	FAnimNextModuleInstance& GetModuleInstance() { return OwnerInstance; }

	// Returns the owning module instance this component lives on
	const FAnimNextModuleInstance& GetModuleInstance() const { return OwnerInstance; }

private:
	// The owning module instance this component lives on
	FAnimNextModuleInstance& OwnerInstance;
};

}
