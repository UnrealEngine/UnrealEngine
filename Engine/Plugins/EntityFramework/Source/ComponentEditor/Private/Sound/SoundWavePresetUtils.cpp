// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sound/SoundWavePresetUtils.h"

#include "Containers/VersePath.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/Notifications/NotificationManager.h"
#include "ISolarisEditorModule.h"
#include "MetasoundEditorSubsystem.h"
#include "MetasoundSource.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "SceneGraphEditorUIUtil.h"
#include "Sound/SoundComponentEditorSettings.h"
#include "Sound/SoundWave.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "SoundWavePresetUtils"

namespace SoundWavePresetUtilsPrivate
{
	UMetaSoundSource* LoadPresetBase(const TSoftObjectPtr<UMetaSoundSource>& InPresetBase)
	{
		UMetaSoundSource* const LoadedPresetBase = InPresetBase.LoadSynchronous();
		if (LoadedPresetBase == nullptr)
		{
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("PresetBaseMissing", "Preset base MetaSound '{0}' could not be loaded. Check the sound component editor settings."), FText::FromString(InPresetBase.ToString())));
		}

		return LoadedPresetBase;
	}

	TArray<USoundWave*> LoadSoundWaves(TConstArrayView<FAssetData> InSoundWaveAssets)
	{
		TArray<USoundWave*> SoundWaves;
		SoundWaves.Reserve(InSoundWaveAssets.Num());

		for (const FAssetData& SoundWaveAsset : InSoundWaveAssets)
		{
			if (USoundWave* const SoundWave = Cast<USoundWave>(SoundWaveAsset.GetAsset()))
			{
				SoundWaves.Add(SoundWave);
			}
		}

		return SoundWaves;
	}

	bool SavePreset(UMetaSoundSource& InPreset)
	{
		constexpr bool bCheckDirty = false;
		constexpr bool bPromptToSave = false;

		return FEditorFileUtils::PromptForCheckoutAndSave({ InPreset.GetOutermost() }, bCheckDirty, bPromptToSave) == FEditorFileUtils::PR_Success;
	}

	// Both Solaris calls block until their build finishes (prompting the user on timeout), so the generated subclass exists once this returns true.
	bool BuildVerse()
	{
		if (!ISolarisEditorModule::IsModuleLoaded())
		{
			return false;
		}

		ISolarisEditorModule& SolarisEditor = ISolarisEditorModule::Get();
		FScopedSlowTask SlowTask(2.0f, LOCTEXT("CreateSoundComponentSlowTask", "Creating sound component..."));
		SlowTask.MakeDialog();

		SlowTask.EnterProgressFrame(1.0f, LOCTEXT("BuildAssetsDigestProgress", "Building Verse assets digest..."));
		if (!SolarisEditor.BuildAssetsDigest())
		{
			return false;
		}

		SlowTask.EnterProgressFrame(1.0f, LOCTEXT("BuildScriptsProgress", "Compiling Verse..."));

		// The preset is already saved, and a user-instigated build would force a prompt to save every dirty asset in the project.
		return SolarisEditor.BuildScripts(ISolarisEditorModule::EBuildScriptsInstigator::Unspecified);
	}

	// Shows an editor notification carrying an "Open Preset" hyperlink to InPreset.
	void ShowPresetNotification(const FText& InText, SNotificationItem::ECompletionState InCompletionState, TNotNull<UObject*> InPreset)
	{
		FNotificationInfo Info(InText);
		Info.ExpireDuration = 8.0f;
		Info.HyperlinkText = LOCTEXT("OpenPresetHyperlink", "Open Preset");
		Info.Hyperlink = FSimpleDelegate::CreateLambda([WeakPreset = TWeakObjectPtr<UObject>(InPreset)]()
		{
			if (UObject* const Preset = WeakPreset.Get())
			{
				GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Preset);
			}
		});

		// AddNotification returns null when notifications are unavailable (e.g. unattended editor sessions).
		const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(InCompletionState);
		}
	}
}

namespace UE::SoundWavePresetUtils
{
	TOptional<FAssetData> CreateMetaSoundPresetFromSoundWaves(TConstArrayView<FAssetData> InSoundWaveAssets, const TSoftObjectPtr<UMetaSoundSource>& InPresetBase, const FString& InDefaultPackagePath)
	{
		using namespace SoundWavePresetUtilsPrivate;

		if (!ensure(!InSoundWaveAssets.IsEmpty()))
		{
			return {};
		}

		// Slate keeps ticking while the Verse build waits on its timeout prompt, so a second drop must not start another creation.
		static bool bCreationInProgress = false;
		if (bCreationInProgress)
		{
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(LOCTEXT("CreationAlreadyInProgress", "A MetaSound preset is already being created from sound waves. Finish that creation first."));

			return {};
		}

		TGuardValue<bool> CreationGuard(bCreationInProgress, true);

		UMetaSoundSource* const PresetBase = LoadPresetBase(InPresetBase);
		if (PresetBase == nullptr)
		{
			return {};
		}

		UMetaSoundEditorSubsystem& MetaSoundEditorSubsystem = UMetaSoundEditorSubsystem::GetChecked();

		// The preset is named after the first wave, pre-sanitized into a valid Verse identifier; the user can still rename it in the dialog.
		const FString PackagePath = !InDefaultPackagePath.IsEmpty() ? InDefaultPackagePath : FPackageName::GetLongPackagePath(InSoundWaveAssets[0].PackageName.ToString());
		const FString BasePackageName = PackagePath / UE::Core::MakeValidVerseIdentifier(GetDefault<USoundComponentEditorSettings>()->PresetAssetNamePrefix + InSoundWaveAssets[0].AssetName.ToString());

		UMetaSoundSource* const Preset = MetaSoundEditorSubsystem.CreateSourcePresetAssetWithDialog(BasePackageName, *PresetBase);
		if (Preset == nullptr)
		{
			return {};
		}

		const FText PresetName = FText::FromString(Preset->GetName());

		MetaSoundEditorSubsystem.InitPresetAsset(*Preset, *PresetBase);

		const TArray<USoundWave*> SoundWaves = LoadSoundWaves(InSoundWaveAssets);

		if (SoundWaves.IsEmpty())
		{
			ShowPresetNotification(FText::Format(LOCTEXT("SoundWavesNotLoaded", "None of the sound waves could be loaded, so '{0}' was created without them assigned."), PresetName), SNotificationItem::CS_Fail, Preset);
		}
		else if (!MetaSoundEditorSubsystem.SetWaveAssetInputDefault(*Preset, SoundWaves))
		{
			ShowPresetNotification(FText::Format(LOCTEXT("NoWaveInput", "The sound waves could not be assigned to a WaveAsset input of preset base '{0}', so '{1}' was created without them."), FText::FromString(PresetBase->GetName()), PresetName), SNotificationItem::CS_Fail, Preset);
		}

		if (!SavePreset(*Preset))
		{
			ShowPresetNotification(FText::Format(LOCTEXT("PresetNotSaved", "'{0}' could not be saved, so it cannot become a sound_component. Save it manually, then Build Verse Code."), PresetName), SNotificationItem::CS_Fail, Preset);

			return {};
		}

		// The Verse digest names the generated sound_component subclass after the preset asset without sanitizing it. The check runs after the
		// save so an invalid name still leaves a fully initialized preset on disk that the user can rename and build.
		if (!UE::Core::FVersePath::IsValidIdent(*Preset->GetName()))
		{
			ShowPresetNotification(FText::Format(LOCTEXT("InvalidVerseIdentifier", "'{0}' is not a valid Verse identifier, so it cannot become a sound_component. Rename it using only letters, digits and underscores, then Build Verse Code."), PresetName), SNotificationItem::CS_Fail, Preset);

			return {};
		}

		if (!BuildVerse())
		{
			ShowPresetNotification(FText::Format(LOCTEXT("VerseBuildFailed", "Created '{0}', but the project's Verse code failed to build. Fix the reported errors and Build Verse Code to use it as a sound_component."), PresetName), SNotificationItem::CS_Fail, Preset);

			return {};
		}

		ShowPresetNotification(FText::Format(LOCTEXT("PresetCreated", "Created MetaSound preset '{0}'."), PresetName), SNotificationItem::CS_Success, Preset);

		// The callers only read the preset's names and object path, so the expensive asset registry tag gathering is skipped.
		return FAssetData(Preset, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering);
	}
}

#undef LOCTEXT_NAMESPACE
