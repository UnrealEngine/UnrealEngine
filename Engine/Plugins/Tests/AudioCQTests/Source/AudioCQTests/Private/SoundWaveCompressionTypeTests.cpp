// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "PackageTools.h"
#include "SoundWaveImportTestBase.h"
#include "SubmixRmsListener.h"
#include "UObject/EnumProperty.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"

// Covers QMetry UE-TC-14974: a Sound Wave's compression type can be changed in the editor, the wave auditions after every change,
// and the change survives saving and reloading the asset
TEST_CLASS_WITH_BASE_AND_FLAGS(SoundWaveCompressionType, "Audio.SoundWave.CompressionType", TSoundWaveImportTestBase, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
{
	static constexpr float SilenceThresholdRMS = 0.0001f;
	static constexpr float SignalThresholdRMS = 0.001f;

	TUniquePtr<AudioCQTests::FScopedSubmixRmsListener> MainSubmixListener;
	TWeakObjectPtr<UAudioComponent> PreviewAudioComponent;
	FString PackageName;
	FString PackageFileName;
	FString SoundWaveObjectPath;

	// Latent commands keep the raw description pointer, so the strings must outlive the command queue
	TArray<TUniquePtr<FString>> CommandDescriptions;

	AFTER_EACH()
	{
		if (GEditor)
		{
			GEditor->ResetPreviewAudioComponent();
		}
		PreviewAudioComponent.Reset();
		MainSubmixListener.Reset();
		ImportedSoundWave.Reset();

		// The reloaded package's linker keeps the file open, which blocks deleting it on Windows
		if (UPackage* Package = PackageName.IsEmpty() ? nullptr : FindPackage(nullptr, *PackageName))
		{
			if (USoundWave* SoundWave = FindObject<USoundWave>(nullptr, *SoundWaveObjectPath))
			{
				SoundWave->ClearFlags(RF_Standalone);
			}
			ResetLoaders(Package);
		}

		const bool bDeletedPackageFile = PackageFileName.IsEmpty() || !IFileManager::Get().FileExists(*PackageFileName) || IFileManager::Get().Delete(*PackageFileName);

		TSoundWaveImportTestBase::TearDown();

		ASSERT_THAT(IsTrue(bDeletedPackageFile, FString::Printf(TEXT("Failed to delete %s"), *PackageFileName)));
	}

	const TCHAR* KeepDescription(FString Description)
	{
		return **CommandDescriptions.Add_GetRef(MakeUnique<FString>(MoveTemp(Description)));
	}

	// Mirrors choosing a value from the Compression Type combo in the Details panel, which writes the property and then notifies the asset
	void ChangeCompressionType(ESoundAssetCompressionType CompressionType)
	{
		FEnumProperty* Property = FindFProperty<FEnumProperty>(USoundWave::StaticClass(), TEXT("SoundAssetCompressionType"));
		ASSERT_THAT(IsNotNull(Property));

		USoundWave& SoundWave = *ImportedSoundWave;
		SoundWave.PreEditChange(Property);
		Property->GetUnderlyingProperty()->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(&SoundWave), static_cast<int64>(CompressionType));
		FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
		SoundWave.PostEditChangeProperty(ChangedEvent);
	}

	void AssertCompressionType(const USoundWave& SoundWave, ESoundAssetCompressionType CompressionType)
	{
		ASSERT_THAT(AreEqual(static_cast<int32>(CompressionType), static_cast<int32>(SoundWave.GetSoundAssetCompressionTypeEnum())));

		// PlatformSpecific and ProjectDefined resolve to a codec chosen by the platform or project settings
		if (CompressionType != ESoundAssetCompressionType::PlatformSpecific && CompressionType != ESoundAssetCompressionType::ProjectDefined)
		{
			ASSERT_THAT(AreEqual(Audio::ToName(CompressionType), SoundWave.GetRuntimeFormat()));
		}
	}

	// Moves the imported wave out of the transient package into a /Temp package so it can be saved and reloaded like a Content Browser asset
	void MoveToTempPackage(USoundWave& SoundWave)
	{
		PackageName = FString::Printf(TEXT("/Temp/AudioCQTests/SoundWaveCompressionType_%s"), *FGuid::NewGuid().ToString());
		PackageFileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());

		UPackage* Package = CreatePackage(*PackageName);
		ASSERT_THAT(IsNotNull(Package));
		ASSERT_THAT(IsTrue(SoundWave.Rename(TEXT("SoundWave"), Package, REN_DontCreateRedirectors | REN_NonTransactional)));
		SoundWave.SetFlags(RF_Standalone);
		SoundWaveObjectPath = SoundWave.GetPathName();
	}

	// Mirrors Asset Actions > Reload on a saved asset
	void SaveAndReload()
	{
		UPackage* Package = FindPackage(nullptr, *PackageName);
		ASSERT_THAT(IsNotNull(Package));

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		ASSERT_THAT(IsTrue(UPackage::SavePackage(Package, ImportedSoundWave.Get(), *PackageFileName, SaveArgs)));

		ImportedSoundWave.Reset();

		FText ErrorMessage;
		const bool bReloaded = UPackageTools::ReloadPackages({ Package }, ErrorMessage, EReloadPackagesInteractionMode::AssumePositive);
		ASSERT_THAT(IsTrue(bReloaded, ErrorMessage.ToString()));

		ImportedSoundWave = TStrongObjectPtr<USoundWave>(FindObject<USoundWave>(nullptr, *SoundWaveObjectPath));
		ASSERT_THAT(IsNotNull(ImportedSoundWave.Get()));
	}

	void AddAuditionCommands(const FString& Description)
	{
		TestCommandBuilder
			.Then([this]()
				{
					MainSubmixListener->Get().Reset();
					PreviewAudioComponent = GEditor->PlayPreviewSound(ImportedSoundWave.Get());
					ASSERT_THAT(IsTrue(PreviewAudioComponent.IsValid()));
				})

			.Until(KeepDescription(FString::Printf(TEXT("Wait for the %s preview to render audible output"), *Description)),
				[this]()
				{
					return PreviewAudioComponent.IsValid() && PreviewAudioComponent->IsPlaying() && MainSubmixListener->Get().GetPeakRMS() > SignalThresholdRMS;
				})

			.Then([this]()
				{
					PreviewAudioComponent->Stop();
					MainSubmixListener->Get().Reset();
				})

			.Until(KeepDescription(FString::Printf(TEXT("Wait for the %s preview to go silent"), *Description)),
				[this]()
				{
					const bool bStopped = !PreviewAudioComponent.IsValid() || !PreviewAudioComponent->IsPlaying();
					return bStopped && MainSubmixListener->Get().GetBuffersReceived() > 0 && MainSubmixListener->Get().GetLatestRMS() < SilenceThresholdRMS;
				});
	}

	void CycleCompressionTypesAndAudition(const TCHAR* FileName, bool bIsAmbisonics = false)
	{
		ASSERT_THAT(IsNotNull(GEditor));

		FAudioDeviceHandle AudioDevice = GEditor->GetMainAudioDevice();
		ASSERT_THAT(IsTrue(AudioDevice.IsValid()));

		USoundWave* SoundWave = Import(TEXT("Flac"), FileName);
		ASSERT_THAT(IsNotNull(SoundWave));

		if (bIsAmbisonics)
		{
			SoundWave->bIsAmbisonics = true;
		}

		MoveToTempPackage(*SoundWave);
		ASSERT_THAT(IsFalse(SoundWaveObjectPath.IsEmpty()));

		MainSubmixListener = MakeUnique<AudioCQTests::FScopedSubmixRmsListener>(AudioDevice, AudioDevice->GetMainSubmixObject());

		const UEnum* CompressionTypeEnum = StaticEnum<ESoundAssetCompressionType>();
		for (int32 Index = 0; Index < CompressionTypeEnum->NumEnums() - 1; ++Index)
		{
			const ESoundAssetCompressionType CompressionType = static_cast<ESoundAssetCompressionType>(CompressionTypeEnum->GetValueByIndex(Index));
			const FString CompressionTypeName = CompressionTypeEnum->GetNameStringByIndex(Index);

			TestCommandBuilder
				.Then([this, CompressionType]()
					{
						ChangeCompressionType(CompressionType);
						AssertCompressionType(*ImportedSoundWave, CompressionType);
					});

			AddAuditionCommands(CompressionTypeName);

			TestCommandBuilder
				.Then([this, CompressionType, bIsAmbisonics]()
					{
						SaveAndReload();
						ASSERT_THAT(IsNotNull(ImportedSoundWave.Get()));
						ASSERT_THAT(AreEqual(bIsAmbisonics, static_cast<bool>(ImportedSoundWave->bIsAmbisonics)));
						AssertCompressionType(*ImportedSoundWave, CompressionType);
					});

			AddAuditionCommands(FString::Printf(TEXT("reloaded %s"), *CompressionTypeName));
		}
	}

	TEST_METHOD(MonoWaveAuditionsAfterEachCompressionTypeChange)
	{
		CycleCompressionTypesAndAudition(TEXT("Mono_48k.flac"));
	}

	TEST_METHOD(StereoWaveAuditionsAfterEachCompressionTypeChange)
	{
		CycleCompressionTypesAndAudition(TEXT("Stereo_48k.flac"));
	}

	TEST_METHOD(QuadWaveAuditionsAfterEachCompressionTypeChange)
	{
		CycleCompressionTypesAndAudition(TEXT("Quad_48k.flac"));
	}

	TEST_METHOD(AmbisonicWaveAuditionsAfterEachCompressionTypeChange)
	{
		CycleCompressionTypesAndAudition(TEXT("Quad_48k.flac"), true);
	}

	TEST_METHOD(Surround5Point1WaveAuditionsAfterEachCompressionTypeChange)
	{
		CycleCompressionTypesAndAudition(TEXT("Surround5Point1_48k.flac"));
	}

	TEST_METHOD(Surround7Point1WaveAuditionsAfterEachCompressionTypeChange)
	{
		CycleCompressionTypesAndAudition(TEXT("Surround7Point1_48k.flac"));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
