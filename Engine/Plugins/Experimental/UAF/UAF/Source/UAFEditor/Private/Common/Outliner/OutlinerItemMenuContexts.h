// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "OutlinerItemMenuContexts.generated.h"

class FUICommandList;
class UAnimNextRigVMAssetEditorData;
class UAnimNextRigVMAssetEntry;
class SSceneOutliner;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::Editor
{
class SCommonOutliner;

UCLASS()
class UVariablesOutlinerItemMenuContext : public UObject
{
	GENERATED_BODY()

public:
	// Currently selected entries
	UPROPERTY()
	TArray<TWeakObjectPtr<UAnimNextRigVMAssetEntry>> WeakEntries;
};

UCLASS()
class UFunctionsOutlinerItemMenuContext : public UObject
{
	GENERATED_BODY()
};

UCLASS()
class UCommonOutlinerItemMenuContext : public UObject
{
	GENERATED_BODY()

public:
	// Currently selected asset's editor data
	UPROPERTY()
	TArray<TWeakObjectPtr<UAnimNextRigVMAssetEditorData>> WeakEditorDatas;

	TWeakPtr<SCommonOutliner> WeakOutliner;
	TWeakPtr<Workspace::IWorkspaceEditor> WeakWorkspaceEditor;
	TWeakPtr<FUICommandList> WeakCommandList;
};

}
