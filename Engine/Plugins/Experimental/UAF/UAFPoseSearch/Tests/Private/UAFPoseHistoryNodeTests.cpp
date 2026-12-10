// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHarness.h"

#include "AnimNode/UAFPoseHistoryNode.h"
#include "Animation/Skeleton.h"
#include "Misc/MemStack.h"
#include "PoseHistoryEvaluation.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "ReferenceSkeleton.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelBinding.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetBinding.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/UAFStack.h"
#include "UAF/ValueRuntime/PoseValueBundle.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#include <catch2/catch_test_macros.hpp>

// The attribute schema of a set binding is cached, so an evaluation context can still be made after the binding loses its skeleton, for example to a force delete.
// The pose history collector reads the skeleton of that context, so it must record nothing and pop its helper when there is none.

TEST_CASE("FUAFPoseHistoryNode.CollectorSkipsContextWithoutSkeleton", "[UAF][UAFPoseSearch][unit][MustPass]")
{
	using namespace UE::UAF;

	TStrongObjectPtr<USkeleton> Skeleton(NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient));
	{
		FReferenceSkeletonModifier Modifier(Skeleton.Get());
		Modifier.Add(FMeshBoneInfo(TEXT("Root"), TEXT("Root"), INDEX_NONE), FTransform::Identity);
	}

	TStrongObjectPtr<UAbstractSkeletonSetBinding> Binding(NewObject<UAbstractSkeletonSetBinding>(GetTransientPackage(), NAME_None, RF_Transient));
	REQUIRE(Binding->SetSkeleton(Skeleton.Get()));
	TStrongObjectPtr<UAbstractSkeletonLabelBinding> LabelBinding(NewObject<UAbstractSkeletonLabelBinding>(GetTransientPackage(), NAME_None, RF_Transient));

	// Making a context caches the schema of the binding.
	REQUIRE(FUAFAnimOpValueEvaluationContext::Create(Binding.Get(), LabelBinding.Get(), nullptr, NAME_None).IsSet());

	// Clear the skeleton the way garbage collection clears a reference to a deleted object, without the setter that resets the cached schema.
	const FObjectPropertyBase* SkeletonProperty = CastField<FObjectPropertyBase>(UAbstractSkeletonSetBinding::StaticClass()->FindPropertyByName(TEXT("Skeleton")));
	REQUIRE(SkeletonProperty != nullptr);
	SkeletonProperty->SetObjectPropertyValue_InContainer(Binding.Get(), nullptr);

	TOptional<FUAFAnimOpValueEvaluationContext> RootContext = FUAFAnimOpValueEvaluationContext::Create(Binding.Get(), LabelBinding.Get(), nullptr, NAME_None);
	REQUIRE(RootContext.IsSet());
	REQUIRE(RootContext->GetSkeleton() == nullptr);

	// FPoseValueBundleStack allocates from the thread's MemStack, which requires a live mark.
	FMemMark MemMark(FMemStack::Get());
	FUAFAnimOpValueEvaluator Evaluator(nullptr, MoveTemp(*RootContext), 0);

	const TSharedPtr<UE::PoseSearch::FGenerateTrajectoryPoseHistory> PoseHistory = MakeShared<UE::PoseSearch::FGenerateTrajectoryPoseHistory>();

	FUAFHistoryCollectorPreAnimOp PreAnimOp;
	PreAnimOp.PoseHistory = PoseHistory;

	FUAFHistoryCollectorPostAnimOp PostAnimOp;
	PostAnimOp.PoseHistory = PoseHistory;
	PostAnimOp.PoseCount = 2;
	PostAnimOp.DeltaTime = 1.0f / 30.0f;

	PreAnimOp.EvaluateValues(Evaluator);

	// The pre anim op pushed a helper that later anim ops read, so the post anim op must pop it on every path.
	TUAFStack<UE::PoseSearch::FPoseHistoryEvaluationHelper>& HelperStack = Evaluator.GetOrCreateStack<UE::PoseSearch::FPoseHistoryEvaluationHelper>(POSE_HISTORY_STACK_NAME);
	REQUIRE(HelperStack.Num() == 1u);

	{
		FPoseValueBundleStack Bundle(Evaluator.GetActiveNamedSet());
		Bundle.InitPoseWithValueSpace(FValueSpace(EValueSpaceType::Local));
		Evaluator.GetEvaluationStack().Push(FPoseValueBundleCoWRef::MakeFrom(MoveTemp(Bundle)));
	}
	PostAnimOp.EvaluateValues(Evaluator);

	CHECK(Evaluator.GetEvaluationStack().Num() == 1u);
	CHECK(PoseHistory->IsEmpty());
	CHECK(HelperStack.Num() == 0u);

	// The post anim op remembers the gap, so it resets the history on the next evaluation with a skeleton.
	CHECK(PostAnimOp.bSkippedCollection);
}
