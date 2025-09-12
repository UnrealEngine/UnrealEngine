// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StateTreeEditorDataClipboardHelpers.generated.h"

namespace UE::StateTreeEditor
{
struct FClipboardEditorData;
}

struct FPropertyBindingBinding;
struct FStateTreeTransition;
struct FStateTreeEditorNode;
struct FStateTreePropertyPathBinding;

class UStateTreeEditorData;

namespace UE::StateTreeEditor
{
void ExportTextAsClipboardEditorData(const FClipboardEditorData& InClipboardEditorData);

bool ImportTextAsClipboardEditorData(const UScriptStruct* InTargetType, TNotNull<UStateTreeEditorData*> InTargetTree, TNotNull<UObject*> InOwner,
                                     FClipboardEditorData& OutClipboardEditorData, bool bValidateBuffer = true);

void RemoveInvalidBindings(TNotNull<UStateTreeEditorData*> InEditorData);

USTRUCT()
struct FClipboardEditorData
{
	GENERATED_BODY()

	void ProcessBuffer(const UScriptStruct* InTargetType, TNotNull<UStateTreeEditorData*> InEditorData, TNotNull<UObject*> InOwner);

	bool IsValid() const
	{
		return bBufferProcessed;
	}

	void Append(TNotNull<const UStateTreeEditorData*> InStateTree, TConstArrayView<FStateTreeEditorNode> InEditorNodes);
	void Append(TNotNull<const UStateTreeEditorData*> InStateTree, TConstArrayView<FStateTreeTransition> InTransitions);

	void Reset();

	TArrayView<FStateTreeEditorNode> GetEditorNodesInBuffer()
	{
		return EditorNodesBuffer;
	}

	TArrayView<FStateTreeTransition> GetTransitionsInBuffer()
	{
		return TransitionsBuffer;
	}

	TArrayView<FStateTreePropertyPathBinding> GetBindingsInBuffer()
	{
		return BindingsBuffer;
	}

private:
	void CollectBindingsForEditorNodes(TNotNull<const UStateTreeEditorData*> InStateTree, TConstArrayView<FStateTreeEditorNode> InEditorNodes);

	UPROPERTY()
	TArray<FStateTreeEditorNode> EditorNodesBuffer;

	UPROPERTY()
	TArray<FStateTreeTransition> TransitionsBuffer;

	UPROPERTY()
	TArray<FStateTreePropertyPathBinding> BindingsBuffer;

	bool bBufferProcessed = false;
};
}
