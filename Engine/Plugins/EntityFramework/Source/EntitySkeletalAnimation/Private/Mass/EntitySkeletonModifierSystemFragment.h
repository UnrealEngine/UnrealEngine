// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "Module/SystemReference.h"
#include "Module/UAFWeakSystemReference.h"
#include "EntityModifierBase.h"
#include "InterfaceInstance.h"
#include "Module/RigUnit_AnimNextModuleEvents.h"
#include "Module/SystemDependency.h"
#include "Variables/UAFInputVariableContext.h"
#include "EntitySkeletonModifierSystemFragment.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

namespace verse
{
class modifier;
}

struct FUAFValueBundle;

// Per-modifier UAF system storage, carried by every skeletal-animation modifier's Mass entity.
USTRUCT()
struct FEntitySkeletonModifierSystemFragment : public FMassFragment
{
	GENERATED_BODY()

	// Check whether the owned system is valid
	bool IsValid() const
	{
		return System.IsValid();
	}
	
	// Add a "tick after InPrerequisite's PrePhysics" prerequisite on this system's PrePhysics event and record it for later removal.
	void AddStaticPrePhysicsPrerequisite(FUAFWeakSystemReference InPrerequisite)
	{
		ensure(!StaticPrerequisiteSystem.IsValid());	// Call RemoveStaticPrePhysicsPrerequisite before this
		const FName PrePhysicsEventName = FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName;
		System.AddSystemEventDependency(PrePhysicsEventName, InPrerequisite, PrePhysicsEventName, UE::UAF::ESystemDependency::Prerequisite);
		StaticPrerequisiteSystem = InPrerequisite;
	}

	// Remove a "tick after InPrerequisite's PrePhysics" prerequisite on this system's PrePhysics event.
	void RemoveStaticPrePhysicsPrerequisite()
	{
		ensure(StaticPrerequisiteSystem.IsValid());	// Call AddStaticPrePhysicsPrerequisite before this
		const FName PrePhysicsEventName = FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName;
		System.RemoveSystemEventDependency(PrePhysicsEventName, StaticPrerequisiteSystem, PrePhysicsEventName, UE::UAF::ESystemDependency::Prerequisite);
		StaticPrerequisiteSystem = FUAFWeakSystemReference();
	}
	
	// Add a "tick after InPrerequisite's PrePhysics" prerequisite on this system's PrePhysics event and record it for later removal
	void AddDynamicPrePhysicsPrerequisite(FUAFWeakSystemReference InPrerequisite)
	{
		ensure(!DynamicPrerequisiteSystem.IsValid());	// Call RemoveDynamicPrePhysicsPrerequisite before this
		const FName PrePhysicsEventName = FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName;
		System.AddSystemEventDependency(PrePhysicsEventName, InPrerequisite, PrePhysicsEventName, UE::UAF::ESystemDependency::Prerequisite);
		DynamicPrerequisiteSystem = InPrerequisite;
	}
	
	// Remove a "tick after InPrerequisite's PrePhysics" prerequisite on this system's PrePhysics event.
	void RemoveDynamicPrePhysicsPrerequisite()
	{
		ensure(DynamicPrerequisiteSystem.IsValid());	// Call AddDynamicPrePhysicsPrerequisite before this
		const FName PrePhysicsEventName = FRigUnit_AnimNextPrePhysicsEvent::DefaultEventName;
		System.RemoveSystemEventDependency(PrePhysicsEventName, DynamicPrerequisiteSystem, PrePhysicsEventName, UE::UAF::ESystemDependency::Prerequisite);
		DynamicPrerequisiteSystem = FUAFWeakSystemReference();
	}

	// Create a UAF system to host the specified 'factory asset', when relevant to the specified mesh impl
	// NOTE: InMeshImpl should be removed in future once we can run UAF systems without a direct mesh_component reference.
	UE_API FUAFWeakSystemReference CreateSystem(TInterfaceInstance<verse::modifier> InModifier, const TInstancedStruct<FUAFSystemFactoryAsset>& InAsset, TNotNull<FMeshEntityComponentImpl_Skinned*> InMeshImpl); 

	// Destroy the system hosted by this fragment
	UE_API void DestroySystem(); 

	// Run the initial tick of this system (in editor only)
	UE_API void RunInitialTickInEditor();
	
	// This modifier's own system: the host running its anim node when it is relevant to a source/stack, or the anim system of an
	// eased target run as a managed sub-entry. Owning; one system per modifier entity.
	UE::UAF::FSystemReference System;

	// The system this modifier's system currently reads its incoming pose from and tick-depends on (the entry below it in the stack,
	// or invalid for the base entry). The modifier records it in OnAttachInput so OnDetachInput can remove the deps.
	FUAFWeakSystemReference DynamicPrerequisiteSystem;

	// An additional system that this modifier's system depends on, such as the target of an easing_modifier  
	FUAFWeakSystemReference StaticPrerequisiteSystem;
	
	// The fragment outlives system swaps, so externally-written Input values persist across them.
	TSharedPtr<UE::UAF::FUAFInputVariableContext> InputVariableContext;
};

// The owning FSystemReference members are move-only, so the struct is non-copyable; opt out of generated copy ops.
template<>
struct TStructOpsTypeTraits<FEntitySkeletonModifierSystemFragment> : public TStructOpsTypeTraitsBase2<FEntitySkeletonModifierSystemFragment>
{
	enum
	{
		WithCopy = false
	};
};

template<>
struct TMassFragmentTraits<FEntitySkeletonModifierSystemFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

namespace verse::Modifiers
{


}

#undef UE_API