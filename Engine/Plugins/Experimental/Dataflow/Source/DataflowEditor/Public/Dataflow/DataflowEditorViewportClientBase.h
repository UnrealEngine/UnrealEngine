// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EditorViewportClient.h"
#include "InputBehaviorSet.h"

class FEditorModeTools;
class FPreviewScene;
class SEditorViewport;
class HHitProxy;
class FDataflowPreviewSceneBase;

class DATAFLOWEDITOR_API FDataflowEditorViewportClientBase : public FEditorViewportClient, public IInputBehaviorSource
{
public:
	using Super = FEditorViewportClient;

	FDataflowEditorViewportClientBase(FEditorModeTools* InModeTools, FPreviewScene* InPreviewScene,  const bool bCouldTickScene, const TWeakPtr<SEditorViewport> InEditorViewportWidget = nullptr);
	
	virtual ~FDataflowEditorViewportClientBase();

protected:

	virtual void OnViewportClicked(HHitProxy* HitProxy) = 0;

	/** Dataflow preview scene from the toolkit */
	FDataflowPreviewSceneBase* DataflowPreviewScene = nullptr;

private:

	// IInputBehaviorSource
	virtual const UInputBehaviorSet* GetInputBehaviors() const override;

	// FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;

	/** Called from constructor/destructor to manage callbacks when settings change */
	void RegisterDelegates();
	void DeregisterDelegates();

	/** Behaviors available to the current viewport */
	TObjectPtr<UInputBehaviorSet> BehaviorSet;

	/** Handle for callback when preview scene profile settings change */
	FDelegateHandle OnAssetViewerSettingsChangedDelegateHandle;

};
