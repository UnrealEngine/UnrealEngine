// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffAgainstFileAction.h"

#include "AssetRegistry/AssetData.h"
#include "DesktopPlatformModule.h"
#include "Diff/NiagaraDiffAssetLoading.h"
#include "Diff/SNiagaraSystemDiff.h"
#include "Framework/Application/SlateApplication.h"
#include "IDesktopPlatform.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "NiagaraSystem.h"

#define LOCTEXT_NAMESPACE "NiagaraDiffAgainstFileAction"

namespace NiagaraDiffAgainstFileAction
{
	void ExecuteForAsset(const FAssetData& SystemAsset)
	{
		UNiagaraSystem* System = Cast<UNiagaraSystem>(SystemAsset.GetAsset());
		IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
		if (System == nullptr || DesktopPlatform == nullptr)
		{
			return;
		}

		TArray<FString> SelectedFiles;
		const void* ParentWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
		const FString DialogTitle = FText::Format(LOCTEXT("DialogTitle", "Choose a Niagara system to diff against {0}"), FText::FromString(System->GetName())).ToString();
		if (!DesktopPlatform->OpenFileDialog(ParentWindowHandle, DialogTitle, FPaths::ProjectContentDir(), FString(), TEXT("Unreal Asset (*.uasset)|*.uasset"), EFileDialogFlags::None, SelectedFiles) || SelectedFiles.IsEmpty())
		{
			return;
		}

		UNiagaraSystem* FileSystem = UE::Niagara::Diff::LoadSystemFromFile(SelectedFiles[0]);
		if (FileSystem == nullptr)
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(LOCTEXT("LoadFailed", "'{0}' could not be loaded as a Niagara system."), FText::FromString(SelectedFiles[0])));
			return;
		}

		FRevisionInfo FileRevision = FRevisionInfo::InvalidRevision();
		FileRevision.Revision = FPaths::ConvertRelativePathToFull(SelectedFiles[0]);
		SNiagaraSystemDiff::OpenDiffWindow(*FileSystem, *System, FileRevision, FRevisionInfo::InvalidRevision());
	}
}

#undef LOCTEXT_NAMESPACE
