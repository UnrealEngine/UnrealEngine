// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ActorEntityBridge.h"
#include "Components/ActorComponent.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "UpdateConnector.h"

namespace verse
{
	class entity;
}

class AActor;
class UActorEntitySubsystem;
class UCapsuleComponent;
class USceneComponent;
class USkeletalMeshComponent;
class UWorld;

enum class Etransform_bridge_origin : uint8;

class FTransformComponentBridge : public TActorEntityBridge<verse::transform_component>
{

public:
	virtual ~FTransformComponentBridge() override;
	virtual void Initialize(TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity) override;
	virtual void Bind() override;
	virtual void UnBind() override;

	bool IsBoundTo(const verse::transform_component& Transform, const USceneComponent& Component, const UActorEntityComponent& ExpectedOwner, uint64 Binding) const;
	bool UnBindForDestruction(UActorEntitySubsystem& ExpectedSubsystem, const TWeakObjectPtr<verse::transform_component>& ExpectedTransform, const TWeakObjectPtr<UActorEntityComponent>& ExpectedOwner, const TWeakObjectPtr<USceneComponent>& ExpectedSceneComponent, uint64 Binding, bool bSuspendForUndo = false);
#if WITH_EDITOR
	void RestoreAfterSceneUndo(UActorEntitySubsystem& ExpectedSubsystem, const TWeakObjectPtr<verse::transform_component>& ExpectedTransform, const TWeakObjectPtr<UActorEntityComponent>& ExpectedOwner, const TWeakObjectPtr<USceneComponent>& ExpectedSceneComponent, uint64 Binding);
#endif

private:
	void UnBindInternal();
#if WITH_EDITOR
	void CancelSceneUndoRestoration();
	TWeakObjectPtr<UActorEntityComponent> SuspendedTransformBridgeOwner;
	uint64 SuspendedTransformBridgeBinding = 0;
#endif
	bool IsCurrentBinding(uint64 Binding) const;
	void OnEntityComponentTransformChanged();
	void OnActorComponentTransformChanged(USceneComponent* SceneComponent, EUpdateTransformFlags UpdateTransformFlags = EUpdateTransformFlags::None, ETeleportType Teleport = ETeleportType::None);
	void OnCapsuleSizeChanged(UCapsuleComponent& CapsuleComponent);
	void OnSmoothedMeshTransformChanged(USceneComponent* MeshComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport);
	/** Mirrors while smoothing draws the root off the capsule, and once more when it stops applying, which puts the entity back on the capsule. */
	void MirrorSmoothedRoot();
	/** The mirror a capsule resize of a simulated proxy character owes, made before the bound world's actors next tick. */
	void OnWorldPreActorTickAfterResize(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	void RefreshTransformOrigin();

	/** Where network smoothing draws the bound root while it is a simulated proxy character's; false, OutTransform untouched, while the entity follows the scene component itself. */
	bool FindSmoothedRootTransform(FTransform& OutTransform) const;

	/** Recomputes how far the entity transform sits from the actor transform, from the origin picked by FindTransformOrigin. Returns true if TransformOffset changed. */
	bool RefreshTransformOffset();

	/**
	 * Uses the origin selected by the entity through transform_bridge_offset_interface.
	 * If the entity doesn't select one, uses the server's replicated default origin when available, or UActorEntitySubsystem::GetDefaultTransformOrigin.
	 */
	Etransform_bridge_origin FindTransformOrigin(const AActor& Actor, const USceneComponent& BoundSceneComponent) const;

	// The entity transform was written since the bridge last synced the two sides, and the bound push hasn't applied it yet.
	bool HasPendingEntityWrite() const;
	uint64 GetEntitySignalSerial() const;

	TWeakObjectPtr<USceneComponent> SceneComponent;
	/** The mesh of the character whose root SceneComponent is, off the authority and without sub-entities: network smoothing moves it every frame it draws a simulated proxy's root somewhere new. */
	TWeakObjectPtr<USkeletalMeshComponent> SmoothedMeshComponent;
	TWeakObjectPtr<verse::transform_component> TransformComponent;
	TWeakObjectPtr<UActorEntitySubsystem> PolicySubsystem;
	TWeakObjectPtr<UActorEntityComponent> TransformBridgeOwner;
	uint64 TransformBridgeBinding = 0;
	FUpdateConnector UpdateTransformConnector;
	bool bBound = false;
	/** Bound while a capsule resize still owes its mirror. */
	FDelegateHandle ResizeMirrorHandle;
	/** The last mirror put the entity on the smoothed root: one more is owed when that stops applying. */
	bool bMirrorsSmoothedRoot = false;
	bool bBinding = false;
	bool bUnbinding = false;

	uint64 SyncedEntitySignalSerial = 0;

	/** World space translation added to the actor transform to produce the entity transform. */
	FVector TransformOffset = FVector::ZeroVector;
};
