// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseCharacterFXEditorModeToolkit.h"

#define UE_API DATAFLOWEDITOR_API

class UEditorInteractiveToolsContext;
class SDataflowConstructionViewport;
class SDataflowSimulationViewport;
class SBaseCharacterFXEditorViewport;

/**
 * The dataflow editor mode toolkit is responsible for the panel on the side in the dataflow editor
 * that shows mode and tool properties. Tool buttons would go in Init().
 * Note: When there are separate viewports/worlds/modemanagers/toolscontexts, this ModeToolkit will track which
 * one is currently active.
 */

class FDataflowEditorModeToolkit : public FBaseCharacterFXEditorModeToolkit
{
public:
	UE_API void Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode);

	// FBaseCharacterFXEditorModeToolkit interface
	UE_API virtual const FSlateBrush* GetActiveToolIcon(const FString& Identifier) const override;

	// FModeToolkit interface
	UE_API virtual void OnToolStarted(UInteractiveToolManager* Manager, UInteractiveTool* Tool) override;
	UE_API virtual void OnToolEnded(UInteractiveToolManager* Manager, UInteractiveTool* Tool) override;

	// IToolkit interface
	UE_API virtual FName GetToolkitFName() const override;
	UE_API virtual FText GetBaseToolkitName() const override;

	UE_API void SetConstructionViewportWidget(TWeakPtr<SDataflowConstructionViewport>);
	UE_API void SetSimulationViewportWidget(TWeakPtr<SDataflowSimulationViewport>);

private:

	// Get the viewport widget associated with the given manager
	// TODO: This should not be necessary any more as we do not run tools in the Simulation Viewport (JIRA UE-201248)
	UE_API SBaseCharacterFXEditorViewport* GetViewportWidgetForManager(UInteractiveToolManager* Manager);

	UE_API UEditorInteractiveToolsContext* GetCurrentToolsContext();

	TWeakPtr<SDataflowConstructionViewport> ConstructionViewportWidget;
	TWeakPtr<SDataflowSimulationViewport> SimulationViewportWidget;
};

#undef UE_API
