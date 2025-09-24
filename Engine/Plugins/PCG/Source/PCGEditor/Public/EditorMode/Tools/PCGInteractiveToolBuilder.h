// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InteractiveToolBuilder.h"
#include "PCGGraph.h"

#include "PCGInteractiveToolBuilder.generated.h"

namespace UE::PCG::EditorMode::Tool
{
	bool BuildTool(UInteractiveTool* InTool);
}

UCLASS()
class PCGEDITOR_API UPCGInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveToolBuilder interface
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	virtual void PostSetupTool(UInteractiveTool* Tool, const FToolBuilderState& SceneState) const override;
	// ~End UInteractiveToolBuilder interface

	void SetToolGraph(UPCGGraph* InGraph) { ToolGraph = InGraph; }
	UPCGGraph* GetToolGraph() const { return ToolGraph; }
private:
	UPROPERTY()
	TObjectPtr<UPCGGraph> ToolGraph;
};

UCLASS()
class PCGEDITOR_API UPCGInteractiveToolWithToolTargetsBuilder : public UInteractiveToolWithToolTargetsBuilder
{
	GENERATED_BODY()

public:
	// ~Begin UInteractiveToolBuilder interface
	virtual void PostSetupTool(UInteractiveTool* Tool, const FToolBuilderState& SceneState) const override;
	// ~End UInteractiveToolBuilder interface

	void SetToolGraph(UPCGGraph* InGraph) { ToolGraph = InGraph; }
	UPCGGraph* GetToolGraph() const { return ToolGraph; }
private:
	UPROPERTY()
	TObjectPtr<UPCGGraph> ToolGraph;
};