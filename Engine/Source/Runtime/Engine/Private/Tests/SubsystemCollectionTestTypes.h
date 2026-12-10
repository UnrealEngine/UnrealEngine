// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Subsystems/Subsystem.h"
#include "Templates/Function.h"

#include "SubsystemCollectionTestTypes.generated.h"

class FSubsystemCollectionBase;
class USubsystemCollectionTestSubsystem;

/** What a subsystem collection test sets up for the test subsystems, and the events they record. */
struct FSubsystemCollectionTestHooks
{
	/** The classes a collection may create. */
	TSet<const UClass*> EnabledClasses;

	/** Called from inside the Initialize of each test subsystem. */
	TFunction<void(USubsystemCollectionTestSubsystem& Subsystem, FSubsystemCollectionBase& Collection)> OnInitialize;

	/** Whether the test subsystems record their Deinitialize. */
	bool bRecordDeinitialize = false;

	/** The events in the order they happened, each as an event name followed by the subsystem's class name. */
	TArray<FString> Events;
};

/**
 * Base class of the subsystems the subsystem collection tests create.
 * Only a collection of this base type creates them, which only the tests make, and only while a test has set Hooks.
 */
UCLASS(Abstract, NotBlueprintable, HideDropdown)
class USubsystemCollectionTestSubsystem : public USubsystem
{
	GENERATED_BODY()

public:
	/** Null outside a running test. */
	inline static FSubsystemCollectionTestHooks* Hooks = nullptr;

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
};

UCLASS(NotBlueprintable, HideDropdown)
class USubsystemCollectionTestPuller : public USubsystemCollectionTestSubsystem
{
	GENERATED_BODY()
};

UCLASS(NotBlueprintable, HideDropdown)
class USubsystemCollectionTestDependency : public USubsystemCollectionTestSubsystem
{
	GENERATED_BODY()
};

UCLASS(NotBlueprintable, HideDropdown)
class USubsystemCollectionTestLate : public USubsystemCollectionTestSubsystem
{
	GENERATED_BODY()
};
