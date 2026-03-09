// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "LODPose.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"

#define UE_API UAFANIMNODE_API

struct FAnimNextGraphLODPose;
struct FRigUnit_RunAnimNode;
struct FUAFAssetInstance;
class UAbstractSkeletonSetBinding;

namespace UE::UAF
{
	namespace Private
	{
		struct FUAFUpdateNodeEntry;
	}

	class FUAFAnimNode;

	/**
	 * FUAFAnimGraphUpdateContext
	 *
	 * Contains the necessary machinery for traversal during the update pass.
	 */
	class FUAFAnimGraphUpdateContext
	{
	public:
		UE_NONCOPYABLE(FUAFAnimGraphUpdateContext);	// We disallow copy/move semantics

		UE_API FUAFAnimGraphUpdateContext(UObject* HostObject, FUAFAssetInstance* VariablesOwner, FUAFAnimNodeReferenceCollector& GCReferences, float DeltaTime);
		UE_API ~FUAFAnimGraphUpdateContext();

		// Returns the current update context in use on this thread or nullptr if none are within our current scope
		UE_API static FUAFAnimGraphUpdateContext* GetCurrentFromTLS();
	
		// Returns the UAF asset that owns the shared variables
		FUAFAssetInstance* GetVariablesOwner();

		// Returns the object that hosts the current graph
		UObject* GetHostObject();

		// Returns a reference collector for anim nodes that need exposure to GC
		FUAFAnimNodeReferenceCollector& GetGCReferences();

		// Returns how much time should the update pass advance by
		float GetDeltaTime() const;
	
	private:
		void QueueForDestruction(FUAFAnimNode* AnimNode);

		FUAFAnimGraphUpdateContext* PreviousContext = nullptr;

		UObject* HostObject = nullptr;
		FUAFAssetInstance* VariablesOwner = nullptr;

		FUAFAnimNodeReferenceCollector& GCReferences;

		TArray<FUAFAnimNode*> NodesPendingDestruction;

		float DeltaTime = 0.0f;

		friend UE_API FEvaluationProgram UpdateGraph(FUAFAnimGraphUpdateContext& UpdateContext, FUAFAnimNode& RootNode);
		friend FUAFAnimNode;
	};

	// Updates the specified animation graph and advances time forward
	// This populates a list of AnimOps
	UE_API FEvaluationProgram UpdateGraph(FUAFAnimGraphUpdateContext& UpdateContext, FUAFAnimNode& RootNode);

	// Encapsulates a phase synchronization contributor
	struct FUAFSyncContributor
	{
		// TODO
	};

	// Evaluates the specified AnimOps to produce a list of phase synchronization contributors
	UE_API TArray<FUAFSyncContributor> EvaluateSyncContributors(const FEvaluationProgram& EvaluationProgram);

	// Encapsulates a UAF notify
	struct FUAFNotify
	{
		// TODO
	};

	// Evaluates the specified AnimOps to produce a list of notifies
	UE_API TArray<FUAFNotify> EvaluateNotifies(const FEvaluationProgram& EvaluationProgram);

	class FUAFEvaluateValuesArgs
	{
	public:
		UE_NONCOPYABLE(FUAFEvaluateValuesArgs);	// We disallow copy/move semantics

		UE_API FUAFEvaluateValuesArgs(const FReferencePose& ReferencePose, int32 LOD, const FEvaluationProgram& EvaluationProgram);

		const FEvaluationProgram& GetEvaluationProgram() const { return EvaluationProgram; }
		const FReferencePose& GetReferencePose() const { return ReferencePose; }
		int32 GetLOD() const { return LOD; }

		// Only set if the new abstract skeleton runtime is enabled
		UAbstractSkeletonSetBinding* GetSkeletonSetBinding() const { return SkeletonSetBinding; }
		FName GetSkeletonSetName() const { return SkeletonSetName; }
		USkeletalMesh* GetSkeletalMesh() const { return SkeletalMesh; }

	private:
		void SetSkeletonSet(UAbstractSkeletonSetBinding* InSkeletonSetBinding, USkeletalMesh* InSkeletalMesh, FName InSkeletonSetName)
		{
			SkeletonSetBinding = InSkeletonSetBinding;
			SkeletonSetName = InSkeletonSetName;
			SkeletalMesh = InSkeletalMesh;
		}

		const FReferencePose& ReferencePose;
		const FEvaluationProgram& EvaluationProgram;

		UAbstractSkeletonSetBinding* SkeletonSetBinding = nullptr;
		USkeletalMesh* SkeletalMesh = nullptr;
		FName SkeletonSetName;

		int32 LOD = 0;

		friend FRigUnit_RunAnimNode;
	};

	// Evaluates the specified AnimOps to produce our value bundle (pose, curves, attributes, etc)
	UE_API void EvaluateValues(const FUAFEvaluateValuesArgs& Args, FAnimNextGraphLODPose& OutputValues);

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline FUAFAssetInstance* FUAFAnimGraphUpdateContext::GetVariablesOwner()
	{
		return VariablesOwner;
	}

	inline UObject* FUAFAnimGraphUpdateContext::GetHostObject()
	{
		return HostObject;
	}

	inline FUAFAnimNodeReferenceCollector& FUAFAnimGraphUpdateContext::GetGCReferences()
	{
		return GCReferences;
	}

	inline float FUAFAnimGraphUpdateContext::GetDeltaTime() const
	{
		return DeltaTime;
	}
}

#undef UE_API
