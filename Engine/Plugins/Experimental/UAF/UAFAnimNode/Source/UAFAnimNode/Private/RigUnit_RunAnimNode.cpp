// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNode/RigUnit_RunAnimNode.h"

#include "Module/AnimNextModuleInstance.h"
#include "UAF/UAFSkeletonUserData.h"
#include "UAFLogging.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/PushAnimSequenceKeyframe.h"
#include "Graph/UAFAnimGraphTrace.h"
#include "TraitInterfaces/IEvaluate.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_RunAnimNode)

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

	FEvaluationProgram EvaluationProgram;
	FUAFAnimGraphUpdateContext Context(EvaluationProgram, ModuleContextData.GetObject(), &ModuleInstance);

	if (WorkData.AnimNodeInstance == nullptr)
	{
		// allocate AnimNode instance
		WorkData.AnimNodeInstance = AnimNode.NodeData.Get().CreateInstance(Context);
	}

	TRACE_UAF_MODULE(ModuleInstance);

	if (WorkData.AnimNodeInstance)
	{
		{
			SCOPED_NAMED_EVENT(AnimNode_Update, FColor::Orange);
			WorkData.AnimNodeInstance->Update(Context, ExecuteContext.GetDeltaTime());
		}

		{
			SCOPED_NAMED_EVENT(AnimNode_ExecuteEvaluationProgram, FColor::Orange);
			
			FEvaluationVM EvaluationVM(EEvaluationFlags::All, RefPose, nullptr, NAME_None, DesiredLOD);
			
			if (!EvaluationProgram.IsEmpty())
			{
				EvaluationProgram.Execute(EvaluationVM);

				TUniquePtr<FKeyframeState> EvaluatedKeyframe;
				if (EvaluationVM.PopValue(KEYFRAME_STACK_NAME, EvaluatedKeyframe))
				{
					Result.LODPose.CopyFrom(EvaluatedKeyframe->Pose);
					Result.Curves.CopyFrom(EvaluatedKeyframe->Curves);
					Result.Attributes.CopyFrom(EvaluatedKeyframe->Attributes);
				}

				TRACE_UAF_EVALUATIONPROGRAM_WITHOWNER(EvaluationProgram, ModuleInstance, ModuleInstance.GetObject());
			}
		}
	}
		
}
