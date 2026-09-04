// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WorkspaceViewportController.h"
#include "UAF/UAFAssetData.h"

class USkeletalMesh;

namespace UE::UAF::AnimNodeEditor
{
	class FAnimTreeViewportController : public Workspace::IWorkspaceViewportController
	{
	public:
		virtual void OnEnter(const FViewportContext& InViewportContext) override;
		virtual void OnExit(FAdvancedPreviewScene* PreviewScene) override;

	private:
		void AddMeshToPreview(FAdvancedPreviewScene* PreviewScene, FSystemAssetHandle InSystemAssetHandle, USkeletalMesh* InSkeletalMesh);

		TArray<AActor*> PreviewActors;
	};
}
