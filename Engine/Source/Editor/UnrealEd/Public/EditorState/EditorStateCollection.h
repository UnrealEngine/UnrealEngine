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

	/** Iterate over each state, making sure iteration is done over dependant states first */
	void ForEachState(TFunctionRef<bool(const UEditorState*, bool)> InFunc, const TArray<TSubclassOf<UEditorState>>& InEditorStateTypeFilter = {}) const
	{
		ForEachState(this, InFunc, InEditorStateTypeFilter);
	}

	/** Iterate over each state, making sure iteration is done over dependant states first */
	void ForEachState(TFunctionRef<bool(UEditorState*, bool)> InFunc, const TArray<TSubclassOf<UEditorState>>& InEditorStateTypeFilter = {})
	{
		ForEachState(this, InFunc, InEditorStateTypeFilter);
	}

	bool HasStates() const
	{
		return !EditorStates.IsEmpty();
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
	template <typename ThisType, typename FuncType>
	static void ForEachState(ThisType* Self, FuncType InFunc, const TArray<TSubclassOf<UEditorState>>& InEditorStateTypeFilter = {})
	{
		// Keep track of processed states to avoid cycles
		TMap<TSubclassOf<UEditorState>, bool> ProcessedStates;

		const auto ProcessState = [&ProcessedStates, &InFunc, Self](UEditorState* StateToProcess)
		{
			auto ProcessStateImpl = [&ProcessedStates, &InFunc, Self](UEditorState* StateToProcess, auto& ProcessStateRef) -> bool
			{
				// Avoid processing dependencies twice
				bool* bProcessedStateResult = ProcessedStates.Find(StateToProcess->GetClass());
				if (!bProcessedStateResult)
				{
					bool bProcessedDependenciesSuccessfully = true;

					// Process the dependencies - Stop if any error is encountered
					for (TSubclassOf<UEditorState> DependencyType : StateToProcess->GetDependencies())
					{
						UEditorState* DependencyState = Self->EditorStates.FindRef(DependencyType);
						bProcessedDependenciesSuccessfully = DependencyState && ProcessStateRef(DependencyState, ProcessStateRef);

						if (!bProcessedDependenciesSuccessfully)
						{
							break;
						}
					}

					// Process the state itself
					bool bSuccess = InFunc(StateToProcess, bProcessedDependenciesSuccessfully);
					ProcessedStates.Add(StateToProcess->GetClass(), bSuccess);
					return bSuccess;
				}
				else
				{
					return *bProcessedStateResult;
				}
			};

			return ProcessStateImpl(StateToProcess, ProcessStateImpl);
		};

		for (const auto& KeyValue : Self->EditorStates)
		{
			if (!InEditorStateTypeFilter.IsEmpty() && !InEditorStateTypeFilter.Contains(KeyValue.Value->GetClass()))
			{
				continue;
			}

			ProcessState(KeyValue.Value);
		}
	}

	typedef TMap<TSubclassOf<UEditorState>, TObjectPtr<UEditorState>> FEditorStateMap;

	UPROPERTY()
	TMap<TSubclassOf<UEditorState>, TObjectPtr<UEditorState>> EditorStates;
	
	friend class UEditorStateSubsystem;
};
