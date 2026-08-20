// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/NonNullPointer.h"
#include "UAF/AnimOpCore/UAFAnimOpEvaluator.h"
#include "UAF/Attributes/UAFAttributeSchema.h"
#include "UAF/UAFCoWRef.h"
#include "UAF/AbstractSkeleton/LabelReference.h"
#include "UAF/ValueRuntime/BoneTransformType.h"
#include "UAF/ValueRuntime/Transformers/Transformer.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "RewindDebugger/UAFTrace.h"
#include "UObject/StrongObjectPtr.h"

#define UE_API UAFANIMNODE_API

class UAbstractSkeletonSetBinding;
class UAbstractSkeletonLabelBinding;
class USkeleton;
struct FUAFLabelBinding;

namespace UE::UAF
{
	// A stack of FPoseValueBundle instances used when sampling sequences and blending their results
	// Their container instances will use the MemStack but internally they can use any allocator
	using FPoseValueBundleCoWRef = TUAFCoWRef<FPoseValueBundle, TMemStackAllocator<>>;
	extern UE_API const FUAFStackName VALUE_STACK_NAME;
	UE_UAF_REGISTER_STACK_TYPE(FPoseValueBundleCoWRef);

	/*
	 * FUAFAnimOpValueEvaluationContext
	 *
	 * Encapsulates the state that controls what values AnimOps should produce.
	 */
	class FUAFAnimOpValueEvaluationContext final
	{
	public:
		// Creates a context that evaluates the named set of the specified set binding
		// Returns an unset value if the binding has no schema for this skeletal mesh, or if that schema has no set with this name
		[[nodiscard]] static UE_API TOptional<FUAFAnimOpValueEvaluationContext> Create(TNonNullPtr<const UAbstractSkeletonSetBinding> SetBinding, TNonNullPtr<const UAbstractSkeletonLabelBinding> LabelBinding, const USkeletalMesh* SkeletalMesh, FName SetName);

		// Returns the abstract skeleton set binding asset we are evaluating with
		[[nodiscard]] TNonNullPtr<const UAbstractSkeletonSetBinding> GetSetBinding() const;

		// Returns the abstract skeleton label binding asset we are evaluating with
        [[nodiscard]] TNonNullPtr<const UAbstractSkeletonLabelBinding> GetLabelBinding() const;

		// Returns the concrete skeleton we are evaluating with, may be nullptr
		[[nodiscard]] const USkeleton* GetSkeleton() const;

		// Returns the skeletal mesh we are evaluating with, may be nullptr
		[[nodiscard]] const USkeletalMesh* GetSkeletalMesh() const;

		// Returns the named set we are currently evaluating with
		[[nodiscard]] const FAttributeNamedSet& GetNamedSet() const;

		// Sets the named set
		// Returns true if we succeeded and the set exists in the current binding, false otherwise
		[[nodiscard]] UE_API bool SetNamedSet(FName SetName);

		// Sets the bone transform type
		void SetBoneTransformType(EBoneTransformType TransformType);

		// Returns the bone transform type
		EBoneTransformType GetBoneTransformType() const;

		// Returns the default attribute values for the current named set
		// Owned by the schema, which this context roots for its own lifetime
		[[nodiscard]] const FPoseValueBundle& GetDefaultAttributeValues() const;

		// Resolves an abstract label into a concrete attribute index for the binding data we're evaluating with
		// Returns invalid index if could not resolve label
		// This index should be cached where possible to avoid expensive lookup
		[[nodiscard]] FAttributeBindingIndex ResolveLabel(const FUAFLabelBinding& LabelBinding) const;

	private:
		FUAFAnimOpValueEvaluationContext(TNonNullPtr<const UAbstractSkeletonSetBinding> SetBinding, TNonNullPtr<const UAbstractSkeletonLabelBinding> LabelBinding, const USkeletalMesh* SkeletalMesh, TNonNullPtr<const UUAFAttributeSchema> AttributeSchema, TNonNullPtr<const FAttributeNamedSet> NamedSet);

		// The set binding we are evaluating with, never null
		const UAbstractSkeletonSetBinding* SetBinding;

		// The label binding we are evaluating with, never null
		const UAbstractSkeletonLabelBinding* LabelBinding;

		// The target skeletal mesh with are evaluating with, may be nullptr
		const USkeletalMesh* SkeletalMesh = nullptr;

		// The target skeleton we are evaluating with
		const USkeleton* Skeleton = nullptr;

		// Rooted for the lifetime of this context.
		// The binding's schema cache is otherwise the only thing keeping the schema alive.
		TStrongObjectPtr<const UUAFAttributeSchema> AttributeSchema;

		// Named set instance to produce an output for, never null
		const FAttributeNamedSet* NamedSet;

		// Default values as specified by the current set binding and named set, never null
		const FPoseValueBundle* DefaultAttributeValues;

		// The current transform type we evaluate with
		EBoneTransformType BoneTransformType = DEFAULT_BONE_TRANSFORM_TYPE;
	};

	/*
	 * FUAFAnimOpValueEvaluator
	 *
	 * The AnimOp value evaluator provides the necessary machinery for value evaluation.
	 */
	class FUAFAnimOpValueEvaluator : public FUAFAnimOpEvaluator
	{
	public:
		// The root context is what the evaluator falls back to, so it has to be built up front, see FUAFAnimOpValueEvaluationContext::Create
		UE_API FUAFAnimOpValueEvaluator(UObject* HostObject, FUAFAnimOpValueEvaluationContext&& RootContext, int32 CurrentLOD);

		// Returns the evaluation stack for value bundles
		// Entries are Copy-on-Write references, so write access to an entry is not write access to the pose it
		// references, and PeekMutable() costs nothing by itself. Only TUAFCoWRef::GetMutable() can fork a pose
		// away from the value it shares. Prefer Peek() when an op only reads, so that the reference it hands
		// back cannot be written through at all
		[[nodiscard]] TUAFStack<FPoseValueBundleCoWRef>& GetEvaluationStack();
		[[nodiscard]] const TUAFStack<FPoseValueBundleCoWRef>& GetEvaluationStack() const;

		// Returns the evaluation context that controls what values we produce
		[[nodiscard]] UE_API const FUAFAnimOpValueEvaluationContext& GetActiveEvaluationContext() const;

		// Returns the named set we are currently evaluating with
		// The evaluator only ever holds valid contexts, so this always resolves
		[[nodiscard]] UE_API const FAttributeNamedSet& GetActiveNamedSet() const;

		// Pushes a new binding and named set to evaluate with
		// Returns true if we succeeded and the set exists in the specified binding, false otherwise
		[[nodiscard]] UE_API bool PushEvaluationContext(TNonNullPtr<const UAbstractSkeletonSetBinding> SetBinding, TNonNullPtr<const UAbstractSkeletonLabelBinding> LabelBinding, const USkeletalMesh* SkeletalMesh, FName SetName);

		// Pushes a new named set to evaluate with
		// Returns true if we succeeded and the set exists in the currently active binding, false otherwise
		[[nodiscard]] UE_API bool PushEvaluationContext(FName SetName);

		// Pushes a new transform type to evaluate with
		UE_API void PushEvaluationContext(EBoneTransformType TransformType);

		// Pops the current active evaluation context
		// Returns whether or not we succeeded (we need to retain at least one named set)
		UE_API bool PopEvaluationContext();

		// Returns the current LOD
		[[nodiscard]] int32 GetCurrentLOD() const;

		// Returns the value transformer map
		[[nodiscard]] const FValueTransformerMapPtr& GetTransformerMap() const;
		
		// Caches a pose value bundle under the specified name for the duration of this evaluation pass.
		// Each name may only be written once per pass — subsequent writes under the same name are ignored and logged as a warning.
		// Read back via FindCachedPose.
		UE_API void CachePose(const FName InPoseName, FPoseValueBundleCoWRef&& Value);

		// Returns a pointer to a previously cached pose in the cached pose map, or nullptr if no entry exists under PoseName.
		// Be aware that holding onto this pointer is not advised. 
		// All cached poses are only valid during the current eval pass and the pointer may be invalidated during that pass if the map grows.
		[[nodiscard]] UE_API const FPoseValueBundleCoWRef* FindCachedPose(const FName InPoseName) const;
		
#if UAF_TRACE_ENABLED
		// Shared per-frame debug context copied from the update pass for value tracing
		FUAFAnimDebugContext DebugContext;
#endif
		
	private:
		// The main evaluation stack for values
		TUAFStack<FPoseValueBundleCoWRef> EvaluationStack;

		// The internal context that controls what values we are producing
		TArray<FUAFAnimOpValueEvaluationContext> EvaluationContextStack;
		
		// Named poses cached by ops during the current evaluation pass
		TMap<FName, FPoseValueBundleCoWRef> CachedPoses;

		// Shared map of value transformers
		FValueTransformerMapPtr ValueTransformerMap;

		// Current LOD we are evaluating at
		int32 CurrentLOD = 0;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline TNonNullPtr<const UAbstractSkeletonSetBinding> FUAFAnimOpValueEvaluationContext::GetSetBinding() const
	{
		return SetBinding;
	}

	inline TNonNullPtr<const UAbstractSkeletonLabelBinding> FUAFAnimOpValueEvaluationContext::GetLabelBinding() const
	{
		return LabelBinding;
	}

	inline const USkeleton* FUAFAnimOpValueEvaluationContext::GetSkeleton() const
	{
		return Skeleton;
	}

	inline const USkeletalMesh* FUAFAnimOpValueEvaluationContext::GetSkeletalMesh() const
	{
		return SkeletalMesh;
	}

	inline const FAttributeNamedSet& FUAFAnimOpValueEvaluationContext::GetNamedSet() const
	{
		return *NamedSet;
	}

	inline void FUAFAnimOpValueEvaluationContext::SetBoneTransformType(EBoneTransformType TransformType)
	{
		BoneTransformType = TransformType;
	}

	inline EBoneTransformType FUAFAnimOpValueEvaluationContext::GetBoneTransformType() const
	{
		return BoneTransformType;
	}

	inline const FPoseValueBundle& FUAFAnimOpValueEvaluationContext::GetDefaultAttributeValues() const
	{
		return *DefaultAttributeValues;
	}

	inline TUAFStack<FPoseValueBundleCoWRef>& FUAFAnimOpValueEvaluator::GetEvaluationStack()
	{
		return EvaluationStack;
	}

	inline const TUAFStack<FPoseValueBundleCoWRef>& FUAFAnimOpValueEvaluator::GetEvaluationStack() const
	{
		return EvaluationStack;
	}

	inline int32 FUAFAnimOpValueEvaluator::GetCurrentLOD() const
	{
		return CurrentLOD;
	}

	inline const FValueTransformerMapPtr& FUAFAnimOpValueEvaluator::GetTransformerMap() const
	{
		return ValueTransformerMap;
	}
}

#undef UE_API
