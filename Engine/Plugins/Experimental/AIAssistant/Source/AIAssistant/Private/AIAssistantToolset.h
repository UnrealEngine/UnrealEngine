// Copyright Epic Games, Inc. All Rights Reserved. 

#pragma once

#include "ToolsetRegistry/Public/BPToolsetRegistry.h"

#include "AIAssistantToolset.generated.h"

class UEdGraph;
class UEdGraphNode;

/// Contains information about the state of the editor that the assistant is currently docked with.
USTRUCT(BlueprintType)
struct FAIAssistantDockContext
{
	GENERATED_USTRUCT_BODY()

public:
	/// The asset instance that is currently being edited (if any).
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	TObjectPtr<UObject> Asset;

	/// The graph instance that is currently being edited (if any).
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	TObjectPtr<UEdGraph> Graph;	

	/// The list of selected graph nodes edited (if any).
	UPROPERTY(BlueprintReadOnly, Category = "AIAssistant")
	TArray<TObjectPtr<UEdGraphNode>> SelectedNodes;
};

/// These functions help the AI assistant inspect its state as it relates to the larger Unreal Editor.
UCLASS(BlueprintType)
class UAIAssistantToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:
	/// Returns information about the part of the unreal UI that the assistant is docked into.	
	/// For example, if the assistant is docked with a Blueprint asset editor, this return
	/// the Blueprint asset that is being edited, which graph is in focus, etc.
	UFUNCTION(BlueprintCallable, Category = "AI Assistant")
	static FAIAssistantDockContext GetDockedContext();

	/// This converts graph information in a dock context into a string that describes it.
	/// This string will represent the entire graph if SelectedNodes is empty.
	UFUNCTION(BlueprintCallable, Category = "AI Assistant")
	static FString GraphToText(const FAIAssistantDockContext& DockContext);
};
