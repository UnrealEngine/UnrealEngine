// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentBrowserDelegates.h"
#include "SSceneOutliner.h"
#include "WorkspaceAssetRegistryInfo.h"

enum class EAnimNextEditorDataNotifType : uint8;
class UAnimNextRigVMAsset;
struct FWorkspaceOutlinerItemExport;
class SPositiveActionButton;
class UAnimNextRigVMAssetEditorData;

namespace UE::Workspace
{
class IWorkspaceEditor;
struct FWorkspaceDocument;
}

namespace UE::UAF::Editor
{

DECLARE_DELEGATE_OneParam(FAssetEditorDataDelegate, UAnimNextRigVMAssetEditorData*)

class SCommonOutliner : public SSceneOutliner
{
	friend class FCommonOutlinerMode;
public:

	SLATE_BEGIN_ARGS(SCommonOutliner) {}
		SLATE_EVENT(FAssetEditorDataDelegate, BindAssetDelegate)
		SLATE_EVENT(FAssetEditorDataDelegate, UnbindAssetDelegate)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FSceneOutlinerInitializationOptions& InitOptions);

	void SetExport(const FWorkspaceOutlinerItemExport& InExport);
	TConstArrayView<TSoftObjectPtr<UAnimNextRigVMAsset>> GetAssetsView() const { return Assets; }	
	void UpdateAssets();
	bool HasAssets() const;

protected:
	void SetAssets(TConstArrayView<TSoftObjectPtr<UAnimNextRigVMAsset>> InAssets);
	void HandleAssetLoaded(const FSoftObjectPath& InSoftObjectPath, UAnimNextRigVMAsset* InAsset);
	void SetHighlightedItem(FSceneOutlinerTreeItemPtr Item) const;
	void ClearHighlightedItem(FSceneOutlinerTreeItemPtr Item) const;
	void RegisterAssetDelegates(const UAnimNextRigVMAsset* InAsset);
	void UnregisterAssetDelegates(const UAnimNextRigVMAsset* InAsset);
private:
	TArray<TSoftObjectPtr<UAnimNextRigVMAsset>> Assets;
	FWorkspaceOutlinerItemExport Export;

	FAssetEditorDataDelegate BindAssetDelegate;
	FAssetEditorDataDelegate UnbindAssetDelegate;
};
}
