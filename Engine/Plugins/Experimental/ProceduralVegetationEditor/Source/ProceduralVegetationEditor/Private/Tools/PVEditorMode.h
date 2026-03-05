// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorViewportClient.h"
#include "PVToolsRegistry.h"
#include "SceneView.h"
#include "Selection.h"

#include "Tools/UEdMode.h"

#include "PVEditorMode.generated.h"


UCLASS()
class UPVEditorMode : public UEdMode
{
	GENERATED_BODY()

public:
	const static FEditorModeID EM_PVEditorModeId;

	UPVEditorMode();

	virtual void Enter() override;
	virtual void Exit() override;

	FPVToolsRegistry& GetToolRegistry() { return *ToolRegistry; }
	const FPVToolsRegistry& GetToolRegistry() const { return *ToolRegistry; }

protected:
	TUniquePtr<FPVToolsRegistry> ToolRegistry;
};
