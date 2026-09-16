// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Module/SystemReference.h"
#include "Templates/NonNullPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API ENTITYSKELETALANIMATION_API

class USkeletalMeshComponent;

namespace verse
{
class mesh_component;
}

namespace UE::EntitySkeletalAnimation
{

/**
 * Publishes the pose an actor-side Animation Blueprint evaluates to a scene-graph mesh (UE-391671). A standalone
 * single-node UAF system republishes the source USkeletalMeshComponent's evaluated pose (tick-ordered after its
 * anim eval) and installs itself as the target mesh_component's external render output, read in place of the
 * modifier-stack render output. The game-side owner that knows both endpoints decides when to create/destroy it
 * and holds all policy around it, including any source-mesh state management.
 *
 * Experimental: do not call this class or copy this pattern into new code. It is a temporary, single-consumer
 * seam that may change or be removed without notice (UE-391671). New consumers would make that removal harder.
 * Drive scene-graph meshes through modifier stacks instead.
 */
class FActorPosePublisher
{
public:
	// Returns null while creation is not possible yet (the target's skinned implementation appears only once its
	// mesh asset resolves) or if system creation fails. Owners retry every frame until creation succeeds. Bones
	// only until the UAF value runtime carries curves/attributes, and the source pose is read a frame late on any
	// tick group that evaluates after PrePhysics.
	UE_EXPERIMENTAL(5.8, "FActorPosePublisher is a temporary single-consumer seam. It may change or be removed without deprecation.")
	[[nodiscard]] static UE_API TUniquePtr<FActorPosePublisher> TryCreate(TNonNullPtr<USkeletalMeshComponent> InSourceMesh, TNonNullPtr<verse::mesh_component> InTargetMesh);

	// Uninstalls from the target unless a newer publisher already rebound it, unhooks the source tick dependency,
	// and releases the system.
	UE_API ~FActorPosePublisher();

	FActorPosePublisher(const FActorPosePublisher&) = delete;
	FActorPosePublisher& operator=(const FActorPosePublisher&) = delete;

	// True while the published system is alive.
	UE_API bool IsValid() const;

#if WITH_EDITOR
	// Runs the system's initial tick so editor worlds that don't tick still produce a pose. Call after all
	// source-mesh state the pose scrape observes (e.g. forced LOD) is in place.
	UE_API void RunInitialTickInEditor() const;
#endif

private:
	FActorPosePublisher() = default;

	TWeakObjectPtr<USkeletalMeshComponent> SourceMesh;
	TWeakObjectPtr<verse::mesh_component> TargetMesh;

	// The publisher system and the root input variable context its host must own one level above it.
	UE::UAF::FSystemReference System;
	TSharedPtr<UE::UAF::FUAFInputVariableContext> InputVariableContext;
};

}

#undef UE_API
