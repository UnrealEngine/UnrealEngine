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
	check(InAsset && InAsset->IsA<UUAFRigVMAsset>());
}

void FAssetCompilationHandler::Compile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, UObject* InAsset)
{
	UUAFRigVMAsset* AnimNextRigVMAsset = CastChecked<UUAFRigVMAsset>(InAsset);
	UncookedOnly::Compilation::RequestAssetCompilation(AnimNextRigVMAsset);
	OnCompileStatusChanged().ExecuteIfBound();
}

void FAssetCompilationHandler::SetAutoCompile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, UObject* InAsset, bool bInAutoCompile)
{
	UUAFRigVMAsset* AnimNextRigVMAsset = CastChecked<UUAFRigVMAsset>(InAsset);
	UUAFRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(AnimNextRigVMAsset);
	EditorData->SetAutoVMRecompile(bInAutoCompile);
}

bool FAssetCompilationHandler::GetAutoCompile(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, const UObject* InAsset) const
{
	const UUAFRigVMAsset* AnimNextRigVMAsset = CastChecked<UUAFRigVMAsset>(InAsset);
	UUAFRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(AnimNextRigVMAsset);
	return EditorData->GetAutoVMRecompile();
}

ECompileStatus FAssetCompilationHandler::GetCompileStatus(TSharedRef<Workspace::IWorkspaceEditor> InWorkspaceEditor, const UObject* InAsset) const
{
	const UUAFRigVMAsset* AnimNextRigVMAsset = CastChecked<UUAFRigVMAsset>(InAsset);
	UUAFRigVMAssetEditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFRigVMAssetEditorData>(AnimNextRigVMAsset);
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
