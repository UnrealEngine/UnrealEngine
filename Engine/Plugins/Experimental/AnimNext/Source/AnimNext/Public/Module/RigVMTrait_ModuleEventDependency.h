// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "RigVMCore/RigVMTrait.h"
#include "RigVMTrait_ModuleEventDependency.generated.h"

struct FTickFunction;

// The relative ordering of a module dependency
UENUM()
enum class EAnimNextModuleEventDependencyOrdering : uint8
{
	// This dependency executes before the specified module event
	Before,
	
	// This dependency executes after the specified module event
	After
};

namespace UE::AnimNext
{
	// Context passed to module dependency functions
	struct FModuleDependencyContext
	{
		FModuleDependencyContext(UObject* InObject, FTickFunction& InTickFunction)
			: Object(InObject)
			, TickFunction(InTickFunction)
		{}
		
		// The object that the module is bound to
		UObject* Object = nullptr;

		// The module's tick function that we want to depend on
		FTickFunction& TickFunction;
	};
}

// A trait that acts as dependency that can be established between an external system and an AnimNext event
USTRUCT(meta=(Hidden))
struct ANIMNEXT_API FRigVMTrait_ModuleEventDependency : public FRigVMTrait
{
	GENERATED_BODY()

	// Override point that adds the dependency
	virtual void OnAddDependency(const UE::AnimNext::FModuleDependencyContext& InContext) const {}

	// Override point that removes the dependency
	virtual void OnRemoveDependency(const UE::AnimNext::FModuleDependencyContext& InContext) const {}

	// The event to execute relative to
	UPROPERTY(EditAnywhere, Category="Dependency", meta=(GetOptions="/Script/AnimNext.AnimNextConfig:GetModuleEventNames"))
	FName EventName = FRigUnit_AnimNextPrePhysicsEvent::EventName;

	// How to execute relative to the event
	UPROPERTY(EditAnywhere, Category="Dependency")
	EAnimNextModuleEventDependencyOrdering Ordering = EAnimNextModuleEventDependencyOrdering::Before;
};