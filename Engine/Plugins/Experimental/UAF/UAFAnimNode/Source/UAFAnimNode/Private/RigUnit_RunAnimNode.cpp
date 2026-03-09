// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/RigUnit_RunAnimNode.h"

#include "Module/AnimNextModuleInstance.h"
#include "UAF/UAFSkeletonUserData.h"
#include "UAFLogging.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/PushAnimSequenceKeyframe.h"
#include "Graph/UAFAnimGraphTrace.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "TraitInterfaces/IEvaluate.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_RunAnimNode)

FRunAnimNodeWorkData::~FRunAnimNodeWorkData()
{
	// Clear our instance before we destroy the reference collector
	if (AnimNodeInstance)
	{
		UE::UAF::FUAFAnimGraphUpdateContext Context(nullptr, nullptr, *GCReferences, 0.0f);
		AnimNodeInstance = nullptr;
	}

	GCReferences = nullptr;
}

FRigUnit_RunAnimNode_Execute()
{
	SCOPED_NAMED_EVENT(UAF_Run_AnimNode, FColor::Orange);

	using namespace UE::UAF;

	const FAnimNextModuleContextData& ModuleContextData = ExecuteContext.GetContextData<FAnimNextModuleContextData>();
	FAnimNextModuleInstance& ModuleInstance = ModuleContextData.GetModuleInstance();

	if (!ReferencePose.ReferencePose.IsValid())
	{
		UAF_RIGUNIT_LOG(Warning, TEXT("Could not run Anim Node - Ref Pose is invalid]")); 
		return;
	}
	
	if (!AnimNode.NodeData.IsValid())
	{
		UAF_RIGUNIT_LOG(Warning, TEXT("Could not run Anim Node - No Anim Node Selected]")); 
		return;
	}

	const UE::UAF::FReferencePose& RefPose = ReferencePose.ReferencePose.GetRef<UE::UAF::FReferencePose>();

	int32 DesiredLOD = LOD;
	if (DesiredLOD == -1)
	{
		DesiredLOD = RefPose.GetSourceLODLevel();
	}

	// TODO: Currently forcing additive flag to false here
	if (Result.LODPose.ShouldPrepareForLOD(RefPose, DesiredLOD, false))
	{
		Result.LODPose.PrepareForLOD(RefPose, DesiredLOD, true, false);
	}

	ensure(Result.LODPose.LODLevel == DesiredLOD);

	// Internally we use memstack allocation, so we need a mark here
	FMemStack& MemStack = FMemStack::Get();
	FMemMark MemMark(MemStack);

	// We allocate a dummy buffer to trigger the allocation of a large chunk if this is the first mark
	// This reduces churn internally by avoiding a chunk to be repeatedly allocated and freed as we push/pop marks
	MemStack.Alloc(size_t(FPageAllocator::SmallPageSize) + 1, 16);

	if (WorkData.GCReferences == nullptr)
	{
		WorkData.GCReferences = MakeShared<FUAFAnimNodeReferenceCollector>();
	}

	FUAFAnimGraphUpdateContext Context(ModuleContextData.GetObject(), &ModuleInstance, *WorkData.GCReferences, ExecuteContext.GetDeltaTime());

	if (WorkData.AnimNodeInstance == nullptr)
	{
		// allocate AnimNode instance
		WorkData.AnimNodeInstance = AnimNode.NodeData.Get().CreateInstance(Context);
	}

	TRACE_UAF_MODULE(ModuleInstance);

	if (WorkData.AnimNodeInstance)
	{
		FEvaluationProgram EvaluationProgram = UpdateGraph(Context, *WorkData.AnimNodeInstance);

		TRACE_UAF_EVALUATIONPROGRAM_WITHOWNER(EvaluationProgram, ModuleInstance, ModuleInstance.GetObject());

		// TODO: Once update pass is done, use AnimOps to compute our phase contributors, we'll need them for the next update
		// TODO: Use AnimOps to compute our notifies

		// Use AnimOps to compute our pose
		{
			FUAFEvaluateValuesArgs EvaluateArgs(RefPose, DesiredLOD, EvaluationProgram);

			if (UseAbstractSkeletonRuntime())
			{
				FUAFSystemOutputComponent& OutputPoseComponent = ModuleInstance.GetComponent<FUAFSystemOutputComponent>();
		
				USkeletalMesh* SkeletalMesh = OutputPoseComponent.GetSkeletalMesh();
				check(SkeletalMesh);
				
				USkeleton* Skeleton = const_cast<USkeleton*>(RefPose.GetSkeletonAsset());
				check(Skeleton);
				
				TNonNullPtr<UUAFSkeletonUserData> UserData = UUAFSkeletonUserData::FromSkeleton(Skeleton);
				UAbstractSkeletonSetBinding* Binding = UserData->GetSetBinding();

				EvaluateArgs.SetSkeletonSet(Binding, SkeletalMesh, AttributeSet);
			}

			EvaluateValues(EvaluateArgs, Result);
		}
	}
}
