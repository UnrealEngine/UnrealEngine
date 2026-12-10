// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TransactionallySafeMutex.h"
#include "ISystemOutputAdapter.h"
#include "Module/UAFModuleInstanceComponent.h"
#include "UObject/ObjectPtr.h"

#include "ActorPosePublisherOutputAdapter.generated.h"

class USkeletalMesh;
struct FMeshEntityComponentImpl_Skinned;

/**
 * The output adapter of an FActorPosePublisher's system. It forwards each call to the target's skinned implementation,
 * and lives as a component of the system, so the system never holds a pointer to the implementation itself.
 *
 * The system calls in on a worker thread. The implementation calls ClearTarget from its destructor on the game thread.
 * Both hold the same lock, so ClearTarget waits for a call in progress, and every later call does nothing.
 */
USTRUCT()
struct FActorPosePublisherOutputAdapter : public FUAFModuleInstanceComponent
#if CPP
	, public UE::UAF::ISystemOutputAdapter
#endif
{
	GENERATED_BODY()

	/** Forward to InTarget, whose mesh the system runs on for as long as it lives. Called on the game thread. */
	void SetTarget(FMeshEntityComponentImpl_Skinned& InTarget);

	/** Stop forwarding. Returns once no call is forwarding to the target. Called on the game thread. */
	void ClearTarget();

	//~ Begin ISystemOutputAdapter interface
	virtual FInputData GetInputData() const override;
	virtual void SignalOutputWritten(const UE::UAF::FModuleTaskContext& InContext) override;
	virtual void SignalOutputFinalized(const UE::UAF::FModuleTaskContext& InContext) override;
	//~ End ISystemOutputAdapter interface

private:
	mutable UE::FTransactionallySafeMutex TargetMutex;

	/** The implementation calls go to, or null once it is destroyed. */
	FMeshEntityComponentImpl_Skinned* Target = nullptr;

	/** The target's mesh, which does not change while the target lives. The system keeps running on it after ClearTarget. */
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> Mesh;

	/** The LOD the target last gave, used after ClearTarget. */
	mutable int32 LastLOD = 0;
};

template<>
struct TStructOpsTypeTraits<FActorPosePublisherOutputAdapter> : public TStructOpsTypeTraitsBase2<FActorPosePublisherOutputAdapter>
{
	// Holds a mutex, and the system holds a pointer to it.
	enum
	{
		WithCopy = false,
	};
};
