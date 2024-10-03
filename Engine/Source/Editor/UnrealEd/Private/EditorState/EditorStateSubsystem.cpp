// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorState/EditorStateSubsystem.h"
#include "EditorState/WorldEditorState.h"
#include "Editor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorStateSubsystem)

UEditorStateSubsystem* UEditorStateSubsystem::Get()
{
	check(GEditor);
	return GEditor->GetEditorSubsystem<UEditorStateSubsystem>();
}

void UEditorStateSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UEditorStateSubsystem::RegisterEditorStateType<UWorldEditorState>();
}

void UEditorStateSubsystem::Deinitialize()
{
	UEditorStateSubsystem::UnregisterEditorStateType<UWorldEditorState>();
	Super::Deinitialize();
}

void UEditorStateSubsystem::RegisterEditorStateType(TSubclassOf<UEditorState> InEditorStateType)
{
	check(!RegisteredEditorStateTypes.Contains(InEditorStateType));
	RegisteredEditorStateTypes.Add(InEditorStateType);
}

void UEditorStateSubsystem::UnregisterEditorStateType(TSubclassOf<UEditorState> InEditorStateType)
{
	check(RegisteredEditorStateTypes.Contains(InEditorStateType));
	RegisteredEditorStateTypes.RemoveSwap(InEditorStateType);
}
	
void UEditorStateSubsystem::CaptureEditorState(FEditorStateCollection& OutState, UObject* InStateOuter)
{
	// Keep track of restored states to avoid cycles
	TSet<TSubclassOf<UEditorState>> ProcessedStates;

	// Process each state, but capture dependencies first
	const auto CaptureState = [&ProcessedStates, &OutState](UEditorState* StateToCapture)
	{
		auto CaptureStateImpl = [&ProcessedStates, &OutState](UEditorState* StateToCapture, auto& CaptureStateRef) -> void
		{
			if (!ProcessedStates.Contains(StateToCapture->GetClass()))
			{
				for (TSubclassOf<UEditorState> DependencyType : StateToCapture->GetDependencies())
				{
					CaptureStateRef(OutState.EditorStates.FindChecked(DependencyType), CaptureStateRef);
				}

				ProcessedStates.Add(StateToCapture->GetClass());
				StateToCapture->CaptureState();
			}
		};

		CaptureStateImpl(StateToCapture, CaptureStateImpl);
	};


	OutState.EditorStates.Reset();

	for (TSubclassOf<UEditorState> EditorStateType : RegisteredEditorStateTypes)
	{
		OutState.EditorStates.Emplace(EditorStateType, NewObject<UEditorState>(InStateOuter, EditorStateType));
	}

	OutState.ForEachState(CaptureState);
}

void UEditorStateSubsystem::RestoreEditorState(const FEditorStateCollection& InState)
{
	// Keep track of restored states to avoid cycles
	TSet<TSubclassOf<UEditorState>> ProcessedStates;	
	
	// Process each state, but restore dependencies first
	const auto RestoreState = [&ProcessedStates, &InState](const UEditorState* StateToRestore)
	{
		auto RestoreStateImpl = [&ProcessedStates, &InState](const UEditorState* StateToRestore, auto& RestoreStateRef) -> void
		{
			if (!ProcessedStates.Contains(StateToRestore->GetClass()))
			{
				for (TSubclassOf<UEditorState> DependencyType : StateToRestore->GetDependencies())
				{
					RestoreStateRef(InState.EditorStates.FindChecked(DependencyType), RestoreStateRef);
				}

				ProcessedStates.Add(StateToRestore->GetClass());
				StateToRestore->RestoreState();
			}
		};

		RestoreStateImpl(StateToRestore, RestoreStateImpl);
	};

	InState.ForEachState(RestoreState);
}
