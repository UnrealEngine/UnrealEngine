// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class IBlueprintEditor;
class SGraphEditor;
class SGraphPanel;
class UEdGraph;
class UEdGraphNode;

/** The graph the user is looking at and the widgets that draw it. */
struct FActiveGraphContext
{
	TSharedPtr<IBlueprintEditor> Editor;
	UEdGraph* Graph = nullptr;
	TSharedPtr<SGraphEditor> GraphEditor;
	SGraphPanel* Panel = nullptr;
	TSet<UEdGraphNode*> Selection;
	/** Why no graph was chosen. Empty when IsValid(). */
	FString FailureReason;

	bool IsValid() const { return Graph != nullptr && GraphEditor.IsValid(); }
};

/** Finds the focused Blueprint graph among all open Blueprint editors. */
class FActiveGraphResolver
{
public:
	static FActiveGraphContext Resolve();
};
