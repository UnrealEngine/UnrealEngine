// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EditorViewportClient.h"
#include "InputBehaviorSet.h"

class FEditorModeTools;
class FPreviewScene;
class SEditorViewport;
class HHitProxy;

class DATAFLOWEDITOR_API FDataflowEditorViewportClientBase : public FEditorViewportClient, public IInputBehaviorSource
{
public:

	FDataflowEditorViewportClientBase(FEditorModeTools* InModeTools, FPreviewScene* InPreviewScene,  const bool bCouldTickScene, const TWeakPtr<SEditorViewport> InEditorViewportWidget = nullptr);

protected:

	virtual void OnViewportClicked(HHitProxy* HitProxy) = 0;

private:

	// IInputBehaviorSource
	virtual const UInputBehaviorSet* GetInputBehaviors() const override;

	TObjectPtr<UInputBehaviorSet> BehaviorSet;
};
