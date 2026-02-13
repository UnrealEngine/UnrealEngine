// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "AnimNextExecuteContext.h"
#include "UAFAssetInstance.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "ConstExprUID.h"

#include "UAFAnimNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	typedef FConstExprUID FAnimNodeInterfaceId;

struct IUAFAnimNodeTimeline
{
	static constexpr FAnimNodeInterfaceId InterfaceId = FConstExprUID::MakeFromString(TEXT("IUAFAnimNodeTimeline"));
	virtual float GetCurrentTime() const = 0;
	virtual float GetLength() const = 0;
	virtual bool IsLooping() const = 0;
	virtual void SetCurrentTime(float CurrentTime) = 0;
	virtual ETypeAdvanceAnim GetTimeAdvanceResult() const = 0;
};


struct IUAFAnimNodeDataHasAsset
{
	static constexpr FAnimNodeInterfaceId InterfaceId = FConstExprUID::MakeFromString(TEXT("IUAFAnimNodeDataHasAsset"));
	virtual UObject* GetAsset() const = 0;
};
	
/**
 * FUAFAnimNodeUpdateContext
 *
 * Contains an Evaluation program, which AnimNodes can add tasks to
 */

struct FUAFAnimNodeUpdateContext
{
	FUAFAnimNodeUpdateContext(FEvaluationProgram& InEvaluationProgram, UObject* InHostObject, FUAFAssetInstance* InVariablesOwner)
	: HostObject(InHostObject), VariablesOwner(InVariablesOwner), EvaluationProgram(InEvaluationProgram) {};
	
	// Appends a new task into the evaluation program, tasks mutate state in the order they have been appended in
	// This means that child nodes need to evaluate first, tasks will usually be appended in IEvaluate::PostEvaluate
	// Tasks are moved into their final memory location, caller can allocate the task anywhere, it is no longer needed after this operation
	// @see FEvaluationProgram, FEvaluationTask, FEvaluationVM
	template<class TaskType>
	void AppendTask(TaskType&& Task) { EvaluationProgram.AppendTask(MoveTemp(Task)); }

	template<class TaskType>
	void AppendTaskPtr(const TSharedPtr<TaskType>& TaskPtr) { EvaluationProgram.AppendTaskPtr(TaskPtr); }
	
	FUAFAssetInstance* GetVariablesOwner()
	{
		return VariablesOwner;
	}

	UObject* GetHostObject()
	{
		return HostObject;
	}
	
private:
	UObject* HostObject;
	FUAFAssetInstance* VariablesOwner;

	FEvaluationProgram& EvaluationProgram;
};
	

/**
 * FUAFAnimNodeInstance
 *
 * Animation Controller Instance
 */
struct FUAFAnimNodeInstance
{	
	virtual ~FUAFAnimNodeInstance()
	{
	}

	virtual void Update(FUAFAnimNodeUpdateContext& Context, float DeltaTime)
	{
		ensureMsgf(false, TEXT("Animation Controller Instance Update Unimplemented!!"));
	}

	virtual void* GetInterface(FAnimNodeInterfaceId Id)
	{
		return nullptr;
	}
	
	template <typename T>
	T* GetInterface()
	{
		return static_cast<T*>(GetInterface(T::InterfaceId));
	}
};


/**
 * FUAFAnimNodeData
 *
 * Animation Controller Data
 */
USTRUCT()
struct FUAFAnimNodeData
{
	GENERATED_BODY()
	
	virtual ~FUAFAnimNodeData()
	{
	}
	
	virtual TSharedPtr<FUAFAnimNodeInstance> CreateInstance(FUAFAnimNodeUpdateContext& Context) const
	{
		ensureMsgf(false, TEXT("AnimNode CreateInstance Unimplemented!!"));
		return nullptr;
	};

	virtual void* GetInterface(FAnimNodeInterfaceId Id)
	{
		return nullptr;
	}
	
	template <typename T>
	T* GetInterface()
	{
		return static_cast<T*>(GetInterface(T::InterfaceId));
	}
	
	template <typename T>
    const T* GetInterface() const 
    {
    	return static_cast<const T*>(const_cast<FUAFAnimNodeData*>(this)->GetInterface(T::InterfaceId));
    }
};

}

#undef UE_API
