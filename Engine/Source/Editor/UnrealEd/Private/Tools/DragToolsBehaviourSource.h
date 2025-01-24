// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InputBehaviorSet.h"
#include "UObject/Object.h"
#include "DragTool_FrustumSelect.h"
#include "DragToolsBehaviourSource.generated.h"

class UEditorInteractiveToolsContext;
class FEditorViewportClient;

/**
 * Hosts Drag Tools and needed behaviors.
 * Handles an Input Behavior Set, and keeps track of currently active Drag tool.
 */
UCLASS(Transient, MinimalAPI)
class UDragToolsBehaviorSource final : public UObject, public IInputBehaviorSource
{
	GENERATED_BODY()

public:
	//~ Begin IInputBehaviorSource
	virtual const UInputBehaviorSet* GetInputBehaviors() const override { return BehaviorSet; }
	//~ End IClickDragBehaviorTarget

	/**
	 * Creates and stores the drag tools.
	 * Instantiates the BehaviorSet hosting all behaviors required by drag tools.
	 *
	 * @param InInteractiveToolsContext: used to retrieve the viewport client used by drag tools. Can be gathered e.g.
	 * @param InViewportClient: the viewport client used by drag tools. (the focussed viewport will be retrieved from the context if set to null).
	 * from UEdMode::GetInteractiveToolsContext.
	 */
	void Initialize(const UEditorInteractiveToolsContext* InInteractiveToolsContext, FEditorViewportClient* InViewportClient = nullptr);

	/**
	 * Returns the drag tool currently being used, if any
	 */
	FDragTool* GetActiveTool() const;

private:
	static int32 GetToolIndex(EDragTool::Type InDragToolType);

	void OnActivateTool(EDragTool::Type InDragToolType);
	void OnDeactivateTool(EDragTool::Type InDragToolType);

	/**
	 * Hosting drag tools behaviors
	 */
	UPROPERTY(Transient)
	TObjectPtr<UInputBehaviorSet> BehaviorSet;

	/**
	 * Available Drag Tools, access by using the index provided by GetToolIndex(EDragTool::Type)
	 */
	TArray<TSharedPtr<FDragTool>> DragTools;

	/**
	 * Which type of Drag tool is currently active
	 */
	int ActiveToolType = -1;
};
