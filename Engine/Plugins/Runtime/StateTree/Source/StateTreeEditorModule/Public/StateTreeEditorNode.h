// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeNodeBase.h"
#include "StateTreeEditorNode.generated.h"

#define UE_API STATETREEEDITORMODULE_API

UENUM()
enum class EStateTreeNodeType : uint8
{
	EnterCondition,
	Evaluator,
	Task,
	TransitionCondition,
	StateParameters,
	PropertyFunction,
};

/**
 * Base for Evaluator, Task and Condition nodes.
 */
USTRUCT()
struct FStateTreeEditorNode
{
	GENERATED_BODY()

	void Reset()
	{
		Node.Reset();
		Instance.Reset();
		InstanceObject = nullptr;
		ID = FGuid();
	}

	/**
	 * This is used to name nodes for runtime, as well as for error reporting.
	 * If the node has a specified name, used that, or else of return the display name of the node.
	 * @return name of the node.
	 */
	UE_API FName GetName() const;

	/**
	 * Get DataView for the node template.
	 * @return DataView for the node template
	 */
	TStructView<FStateTreeNodeBase> GetNode() const
	{
		return TStructView<FStateTreeNodeBase>(Node.GetScriptStruct(), const_cast<uint8*>(Node.GetMemory()));
	}

	/**
	 * Get ID for the node template, which is different from the ID for the Instance.
	 * @return ID for the node template
	 */
	FGuid GetNodeID() const
	{
		return FGuid::Combine(ID, FGuid::NewDeterministicGuid(TEXT("Node Struct")));
	}

	FStateTreeDataView GetInstance() const
	{
		return InstanceObject ? FStateTreeDataView(InstanceObject) : FStateTreeDataView(const_cast<FInstancedStruct&>(Instance));
	}

	FStateTreeDataView GetInstance()
	{
		return InstanceObject ? FStateTreeDataView(InstanceObject) : FStateTreeDataView(Instance);
	}

	UPROPERTY(EditDefaultsOnly, Category = Node)
	FInstancedStruct Node;

	UPROPERTY(EditDefaultsOnly, Category = Node)
	FInstancedStruct Instance;

	UPROPERTY(EditDefaultsOnly, Instanced, Category = Node)
	TObjectPtr<UObject> InstanceObject = nullptr;

	/**
	 * ID for the node instance.
	 */
	UPROPERTY(EditDefaultsOnly, Category = Node)
	FGuid ID;

	UPROPERTY(EditDefaultsOnly, Category = Node)
	uint8 ExpressionIndent = 0;

	UPROPERTY(EditDefaultsOnly, Category = Node)
	EStateTreeExpressionOperand ExpressionOperand = EStateTreeExpressionOperand::And;
};

template <typename T>
struct TStateTreeEditorNode : public FStateTreeEditorNode
{
	using NodeType = T;
	inline T& GetNode() { return Node.template GetMutable<T>(); }
	inline typename T::FInstanceDataType& GetInstanceData() { return Instance.template GetMutable<typename T::FInstanceDataType>(); }
};

#undef UE_API
