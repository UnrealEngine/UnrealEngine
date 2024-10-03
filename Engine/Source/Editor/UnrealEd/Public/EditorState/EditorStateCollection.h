// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorState/EditorState.h"
#include "Templates/EnableIf.h"
#include "EditorStateCollection.generated.h"

/**
 * An immutable collection of editor state objects that can be queried and iterated upon.
  */
USTRUCT()
struct FEditorStateCollection
{
	GENERATED_BODY()

	template <typename TEditorStateType>
	typename TEnableIf<TIsDerivedFrom<TEditorStateType, UEditorState>::IsDerived, bool>::Type HasState() const
	{
		return EditorStates.Contains(TEditorStateType::StaticClass());
	}

	template <typename TEditorStateType>
	typename TEnableIf<TIsDerivedFrom<TEditorStateType, UEditorState>::IsDerived, const TEditorStateType*>::Type GetState() const
	{
		const TObjectPtr<UEditorState>* EditorStatePtr = EditorStates.Find(TEditorStateType::StaticClass());
		return EditorStatePtr ? CastChecked<TEditorStateType>((*EditorStatePtr).Get()) : nullptr;
	}

	template <typename TEditorStateType>
	typename TEnableIf<TIsDerivedFrom<TEditorStateType, UEditorState>::IsDerived, const TEditorStateType&>::Type GetStateChecked() const
	{
		const TObjectPtr<UEditorState>& EditorState = EditorStates.FindChecked(TEditorStateType::StaticClass());
		return *CastChecked<TEditorStateType>(EditorState.Get());
	}

	void ForEachState(TFunctionRef<void(const UEditorState*)> InFunc) const
	{
		for (const TPair<TSubclassOf<UEditorState>, TObjectPtr<UEditorState>>& KeyValue : EditorStates)
		{
			InFunc(KeyValue.Value);
		}
	}

	TArray<UEditorState*> GetStates() const
	{
		TArray<UEditorState*> Values;

		for (const TPair<TSubclassOf<UEditorState>, TObjectPtr<UEditorState>>& KeyValue : EditorStates)
		{
			Values.Add(KeyValue.Value);
		}
	
		return Values;
	}

private:
	void ForEachState(TFunctionRef<void(UEditorState*)> InFunc)
	{
		for (const TPair<TSubclassOf<UEditorState>, TObjectPtr<UEditorState>>& KeyValue : EditorStates)
		{
			InFunc(KeyValue.Value);
		}
	}

	UPROPERTY()
	TMap<TSubclassOf<UEditorState>, TObjectPtr<UEditorState>> EditorStates;
	
	friend class UEditorStateSubsystem;
};
