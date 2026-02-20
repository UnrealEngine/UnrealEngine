// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "UAFAssetInstance.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * FUAFAnimGraphUpdateContext
	 *
	 * Contains the necessary machinery for traversal during the update pass.
	 */
	class FUAFAnimGraphUpdateContext
	{
	public:
		FUAFAnimGraphUpdateContext(FEvaluationProgram& InEvaluationProgram, UObject* InHostObject, FUAFAssetInstance* InVariablesOwner);
	
		// Appends a new task into the evaluation program, tasks mutate state in the order they have been appended in
		// This means that child nodes need to evaluate first, tasks will usually be appended in IEvaluate::PostEvaluate
		// Tasks are moved into their final memory location, caller can allocate the task anywhere, it is no longer needed after this operation
		// @see FEvaluationProgram, FEvaluationTask, FEvaluationVM
		template<class TaskType>
		void AppendTask(TaskType&& Task);

		template<class TaskType>
		void AppendTaskPtr(const TSharedPtr<TaskType>& TaskPtr);
	
		FUAFAssetInstance* GetVariablesOwner();

		UObject* GetHostObject();
	
	private:
		UObject* HostObject;
		FUAFAssetInstance* VariablesOwner;

		FEvaluationProgram& EvaluationProgram;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline FUAFAnimGraphUpdateContext::FUAFAnimGraphUpdateContext(FEvaluationProgram& InEvaluationProgram, UObject* InHostObject, FUAFAssetInstance* InVariablesOwner)
		: HostObject(InHostObject)
		, VariablesOwner(InVariablesOwner)
		, EvaluationProgram(InEvaluationProgram)
	{
	}

	template<class TaskType>
	inline void FUAFAnimGraphUpdateContext::AppendTask(TaskType&& Task)
	{
		EvaluationProgram.AppendTask(MoveTemp(Task));
	}

	template<class TaskType>
	inline void FUAFAnimGraphUpdateContext::AppendTaskPtr(const TSharedPtr<TaskType>& TaskPtr)
	{
		EvaluationProgram.AppendTaskPtr(TaskPtr);
	}

	inline FUAFAssetInstance* FUAFAnimGraphUpdateContext::GetVariablesOwner()
	{
		return VariablesOwner;
	}

	inline UObject* FUAFAnimGraphUpdateContext::GetHostObject()
	{
		return HostObject;
	}
}

#undef UE_API
