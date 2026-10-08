// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorkspaceViewportController.h"

#define UE_API UAFEDITOR_API

class AActor;
class FAdvancedPreviewScene;
class USkeletalMesh;
class UUAFComponent;
class UUAFViewportSceneDescription;

namespace UE::UAF::Editor
{

// Previews an asset on the meshes named by the scene description, rebuilding whenever the asset is compiled.
// Assets the asset factory cannot run show their meshes un-animated.
class FUAFViewportControllerBase : public Workspace::IWorkspaceViewportController
{
public:
	UE_API virtual ~FUAFViewportControllerBase() override;

	UE_API virtual void OnEnter(const FViewportContext& InViewportContext) override;
	UE_API virtual void OnExit(FAdvancedPreviewScene* InPreviewScene) override;

protected:
	// False leaves the meshes un-animated
	UE_API virtual bool CanRunAsset(const UObject* InAsset) const;

	// Override to supply a representation the asset factory does not produce; false leaves the mesh un-animated
	UE_API virtual bool ApplyAsset(UUAFComponent* InComponent, UObject* InAsset) const;

private:
	void BuildPreview();
	void RebuildPreview();
	void DestroyPreview(FAdvancedPreviewScene* InPreviewScene);
	void AddMeshToPreview(UObject* InAsset, USkeletalMesh* InSkeletalMesh, bool bInRunAsset);
	void StopListeningForChanges();

	TWeakObjectPtr<UObject> WeakPreviewedAsset;
	TWeakObjectPtr<UUAFViewportSceneDescription> WeakSceneDescription;
	TWeakPtr<Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
	FAdvancedPreviewScene* PreviewScene = nullptr;
	FDelegateHandle CompileJobStartedHandle;
	FDelegateHandle CompileJobBatchFinishedHandle;
	FDelegateHandle AssetCompiledHandle;

	TArray<TWeakObjectPtr<AActor>> PreviewActors;
	TArray<TWeakObjectPtr<UUAFComponent>> PreviewComponents;
};

}

#undef UE_API
