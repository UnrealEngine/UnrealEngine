// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioAssetEditorSubsystem.h"

#include "AssetImportTask.h"
#include "AssetToolsModule.h"
#include "AudioEditorScriptingUtils.h"
#include "EditorReimportHandler.h"
#include "EditorFramework/AssetImportData.h"
#include "Factories/SoundFactory.h"
#include "HAL/FileManager.h"
#include "IAudioEndpoint.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundWave.h"
#include "UObject/StrongObjectPtr.h"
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

TArray<FName> UAudioAssetEditorSubsystem::GetAvailableEndpointTypes() const
{
	return IAudioEndpointFactory::GetAvailableEndpointTypes();
}

void UAudioAssetEditorSubsystem::SetSubmixEndpointType(UEndpointSubmix* Submix, FName EndpointType)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("SetSubmixEndpointType");
	if (!Submix)
	{
		RaiseError(FunctionName, TEXT("Submix must not be None"));
		return;
	}

	// Store the registered spelling, since FName comparison ignores case but keeps whichever spelling the caller passed.
	const TArray<FName> AvailableTypes = GetAvailableEndpointTypes();
	const FName* AvailableType = AvailableTypes.FindByKey(EndpointType);
	if (!AvailableType)
	{
		const FString AvailableList = FString::JoinBy(AvailableTypes, TEXT(", "), [](const FName& Type) { return Type.ToString(); });
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' is not an available endpoint type for '%s'; available types are: %s"),
			*EndpointType.ToString(), *ToDisplayPath(Submix), *AvailableList));
		return;
	}

	if (Submix->EndpointType.IsEqual(*AvailableType, ENameCase::CaseSensitive))
	{
		return;
	}

	if (!CheckCanWriteAsset(FunctionName, Submix))
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SetSubmixEndpointType", "Set Submix Endpoint Type"));

	// The submix PreEditChange override doesn't call Modify, so record the undo state here.
	Submix->Modify();

	// The change notification is what re-registers the submix with running audio devices. PreEditChange is protected
	// on the submix classes, so dispatch through UObject.
	FProperty* EndpointTypeProperty = FindFProperty<FProperty>(UEndpointSubmix::StaticClass(), GET_MEMBER_NAME_CHECKED(UEndpointSubmix, EndpointType));
	static_cast<UObject*>(Submix)->PreEditChange(EndpointTypeProperty);
	Submix->EndpointType = *AvailableType;
	FPropertyChangedEvent ChangedEvent(EndpointTypeProperty, EPropertyChangeType::ValueSet);
	Submix->PostEditChangeProperty(ChangedEvent);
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

USoundWave* UAudioAssetEditorSubsystem::ImportSoundWave(
	const FString& SourceFile,
	const FString& PackagePath,
	const FString& AssetName,
	USoundWave* TemplateSoundWave)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("ImportSoundWave");
	FString InternalPackagePath;
	if (!CheckCanCreateAssetClass(FunctionName, USoundWave::StaticClass())
		|| !CheckCanCreateAsset(FunctionName, PackagePath, AssetName, InternalPackagePath)
		|| (TemplateSoundWave && !CheckCanReadAsset(FunctionName, TemplateSoundWave)))
	{
		return nullptr;
	}

	if (SourceFile.IsEmpty())
	{
		RaiseError(FunctionName, TEXT("SourceFile must not be empty"));
		return nullptr;
	}

	const FString Filename = FPaths::ConvertRelativePathToFull(SourceFile);
	if (!IFileManager::Get().FileExists(*Filename))
	{
		RaiseError(FunctionName, FString::Printf(TEXT("source file '%s' does not exist"), *Filename));
		return nullptr;
	}

	// An automated import skips the factory's own template lookup, which reads the Content Browser selection.
	USoundFactory* Factory = NewObject<USoundFactory>();
	Factory->SuppressImportDialogs();
	Factory->SetTemplateSoundWave(TemplateSoundWave);

	const TStrongObjectPtr<UAssetImportTask> Task(NewObject<UAssetImportTask>());
	Task->Filename = Filename;
	Task->DestinationPath = InternalPackagePath;
	Task->DestinationName = AssetName;
	Task->Factory = Factory;
	Task->bAutomated = true;
	Task->bSave = false;
	FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().ImportAssetTasks({ Task.Get() });

	for (UObject* Imported : Task->GetObjects())
	{
		if (USoundWave* SoundWave = Cast<USoundWave>(Imported))
		{
			return SoundWave;
		}
	}
	RaiseError(FunctionName, FString::Printf(TEXT("failed to import '%s'; the output log has details"), *Filename));
	return nullptr;
}

#undef LOCTEXT_NAMESPACE
