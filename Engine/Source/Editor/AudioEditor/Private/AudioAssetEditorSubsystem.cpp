// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioAssetEditorSubsystem.h"

#include "AudioEditorScriptingUtils.h"
#include "EditorReimportHandler.h"
#include "EditorFramework/AssetImportData.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundWave.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioAssetEditorSubsystem)

#define LOCTEXT_NAMESPACE "AudioAssetEditorSubsystem"

void UAudioAssetEditorSubsystem::SetSubmixParent(USoundSubmixBase* Submix, USoundSubmixBase* NewParent)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("SetSubmixParent");
	if (!Submix)
	{
		RaiseError(FunctionName, TEXT("Submix must not be None"));
		return;
	}

	USoundSubmixWithParentBase* SubmixWithParent = Cast<USoundSubmixWithParentBase>(Submix);
	if (!SubmixWithParent)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' is an endpoint submix and cannot have a parent"), *ToDisplayPath(Submix)));
		return;
	}

	USoundSubmixBase* OldParent = SubmixWithParent->ParentSubmix;
	if (OldParent == NewParent)
	{
		return;
	}

	if (NewParent)
	{
		if (NewParent == Submix)
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' cannot be its own parent"), *ToDisplayPath(Submix)));
			return;
		}

		if (Submix->IsDynamic(false /* bIncludeAncestors */))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' is dynamic and cannot have a static parent"), *ToDisplayPath(Submix)));
			return;
		}

		if (SubmixUtils::FindInGraph(Submix, NewParent, false /* bStartFromRoot */))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("parenting '%s' to '%s' would create a loop"), *ToDisplayPath(Submix), *ToDisplayPath(NewParent)));
			return;
		}

		if (!SubmixUtils::AreSubmixFormatsCompatible(Submix, NewParent))
		{
			RaiseError(FunctionName, FString::Printf(TEXT("'%s' and '%s' have incompatible soundfield formats"), *ToDisplayPath(Submix), *ToDisplayPath(NewParent)));
			return;
		}
	}

	if (!CheckCanWriteAsset(FunctionName, Submix)
		|| (NewParent && !CheckCanWriteAsset(FunctionName, NewParent))
		|| (OldParent && !CheckCanWriteAsset(FunctionName, OldParent)))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetSubmixParent", "Set Submix Parent"));

	// SetParentSubmix modifies the child and old parent but not the new parent, whose child list it also changes.
	if (NewParent)
	{
		NewParent->Modify();
	}
	SubmixWithParent->SetParentSubmix(NewParent);

	// The change notification is what re-registers the submix with running audio devices. The override is protected
	// on the submix classes, so dispatch through UObject.
	FProperty* ParentProperty = FindFProperty<FProperty>(USoundSubmixWithParentBase::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundSubmixWithParentBase, ParentSubmix));
	FPropertyChangedEvent ChangedEvent(ParentProperty);
	static_cast<UObject*>(SubmixWithParent)->PostEditChangeProperty(ChangedEvent);

	SubmixUtils::RefreshEditorForSubmix(Submix);
}

void UAudioAssetEditorSubsystem::SaveAudioSettings()
{
	UAudioSettings* Settings = GetMutableDefault<UAudioSettings>();
	UE::Audio::EditorScripting::SaveDefaultConfig(TEXT("SaveAudioSettings"), *Settings, Settings->GetDefaultConfigFilename());
}

void UAudioAssetEditorSubsystem::ReimportSoundWave(USoundWave* SoundWave, const FString& SourceFile)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("ReimportSoundWave");
	if (!SoundWave)
	{
		RaiseError(FunctionName, TEXT("SoundWave must not be None"));
		return;
	}

	if (!CheckCanWriteAsset(FunctionName, SoundWave))
	{
		return;
	}

	UAssetImportData* ImportData = SoundWave->AssetImportData;
	if (!ImportData)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no import data"), *ToDisplayPath(SoundWave)));
		return;
	}

	const FString PreviousFile = ImportData->GetFirstFilename();
	const FString Filename = SourceFile.IsEmpty() ? PreviousFile : FPaths::ConvertRelativePathToFull(SourceFile);
	if (Filename.IsEmpty())
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no source file; pass SourceFile"), *ToDisplayPath(SoundWave)));
		return;
	}

	if (!IFileManager::Get().FileExists(*Filename))
	{
		RaiseError(FunctionName, FString::Printf(TEXT("source file '%s' does not exist"), *Filename));
		return;
	}

	// Point the import data at the new file up front: handing it to the reimport manager as a preferred file instead
	// makes the sound reimport handler prompt when the extension changes.
	const bool bChangesFile = Filename != PreviousFile;
	if (bChangesFile)
	{
		ImportData->UpdateFilenameOnly(Filename);
	}

	if (!FReimportManager::Instance()->Reimport(SoundWave, false /* bAskForNewFileIfMissing */, false /* bShowNotification */, FString(), nullptr, INDEX_NONE, false /* bForceNewFile */, true /* bAutomated */))
	{
		if (bChangesFile)
		{
			ImportData->UpdateFilenameOnly(PreviousFile);
		}
		RaiseError(FunctionName, FString::Printf(TEXT("failed to reimport '%s' from '%s'; the output log has details"), *ToDisplayPath(SoundWave), *Filename));
	}
}

#undef LOCTEXT_NAMESPACE
