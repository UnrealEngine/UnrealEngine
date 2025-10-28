// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetCompilationHandler.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "UAFCompilationScope.h"
#include "UncookedOnlyUtils.h"

namespace UE::UAF::Editor
{

FAssetCompilationHandler::FAssetCompilationHandler(const UObject* InAsset)
{
	check(InAsset && InAsset->IsA<UAnimNextRigVMAsset>());
}

void FAssetCompilationHandler::Compile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, UObject* InAsset)
{
	UAnimNextRigVMAsset* AnimNextRigVMAsset = CastChecked<UAnimNextRigVMAsset>(InAsset);
	UncookedOnly::Compilation::RequestAssetCompilation(AnimNextRigVMAsset);
	OnCompileStatusChanged().ExecuteIfBound();
}

void FAssetCompilationHandler::SetAutoCompile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, UObject* InAsset, bool bInAutoCompile)
{
	UAnimNextRigVMAsset* AnimNextRigVMAsset = CastChecked<UAnimNextRigVMAsset>(InAsset);
	UAnimNextRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(AnimNextRigVMAsset);
	EditorData->SetAutoVMRecompile(bInAutoCompile);
}

bool FAssetCompilationHandler::GetAutoCompile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, const UObject* InAsset) const
{
	const UAnimNextRigVMAsset* AnimNextRigVMAsset = CastChecked<UAnimNextRigVMAsset>(InAsset);
	UAnimNextRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(AnimNextRigVMAsset);
	return EditorData->GetAutoVMRecompile();
}

ECompileStatus FAssetCompilationHandler::GetCompileStatus(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, const UObject* InAsset) const
{
	const UAnimNextRigVMAsset* AnimNextRigVMAsset = CastChecked<UAnimNextRigVMAsset>(InAsset);
	UAnimNextRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(AnimNextRigVMAsset);
	if(EditorData->bErrorsDuringCompilation)
	{
		return ECompileStatus::Error;
	}

	if(EditorData->bWarningsDuringCompilation)
	{
		return ECompileStatus::Warning;
	}

	if(EditorData->IsDirtyForRecompilation())
	{
		return ECompileStatus::Dirty;
	}

	return ECompileStatus::UpToDate;
}

}
