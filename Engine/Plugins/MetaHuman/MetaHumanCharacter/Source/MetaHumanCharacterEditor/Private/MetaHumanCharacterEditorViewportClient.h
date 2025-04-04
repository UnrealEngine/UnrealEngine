// Copyright Epic Games, Inc.All Rights Reserved.

#pragma once

#include "EditorViewportClient.h"
#include "UObject/WeakInterfacePtr.h"

class UMetaHumanCharacter;
class IMetaHumanCharacterEditorActorInterface;
enum class EMetaHumanCharacterCameraFrame : uint8;
enum class EMetaHumanCharacterRenderingQuality : uint8;

class FMetaHumanCharacterViewportClient : public FEditorViewportClient
{
public:
	FMetaHumanCharacterViewportClient(
		FEditorModeTools* InModeTools, 
		FPreviewScene* InPreviewScene, 
		TWeakInterfacePtr<IMetaHumanCharacterEditorActorInterface> InEditingActor,
		TWeakObjectPtr<UMetaHumanCharacter> InCharacter);

	//~Begin FEditorViewportClient interface
	virtual void Tick(float InDeltaSeconds) override;
	virtual bool InputAxis(const FInputKeyEventArgs& InEventArgs) override;
	virtual void OverridePostProcessSettings(FSceneView& View) override;
	virtual void SetupViewForRendering(FSceneViewFamily& InViewFamily, FSceneView& InOutView) override;
	//~End FEditorViewportClientInterface

	TWeakInterfacePtr<IMetaHumanCharacterEditorActorInterface> WeakCharacterActor;
	TWeakObjectPtr<UMetaHumanCharacter> WeakCharacter;

	void FocusOnFace();

	void FocusOnBody();

	void FocusOnSelectedFrame(EMetaHumanCharacterCameraFrame SelectedFrame);

	void ChangeRenderQuality(EMetaHumanCharacterRenderingQuality InRenderQuality);

private:
	
	struct FPostProcessSettings PostProcessSettings;

	void SetTransmissionForAllLights(bool bTransmissionEnabled);


};
