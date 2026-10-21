// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformEditorSubsystem.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetToolsModule.h"
#include "Audio.h"
#include "AudioEditorModule.h"
#include "AudioEditorScriptingUtils.h"
#include "Misc/NamePermissionList.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundWaveProcedural.h"
#include "UObject/Package.h"
#include "WaveformEditorWaveWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaveformEditorSubsystem)

USoundWave* UWaveformEditorSubsystem::ExportTransformedSoundWave(
	USoundWave* SoundWave,
	const FString& PackagePath,
	const FString& AssetName,
	EWaveformExportChannelFormat ChannelFormat)
{
	using namespace UE::Audio::EditorScripting;

	const TCHAR* FunctionName = TEXT("ExportTransformedSoundWave");
	if (!SoundWave)
	{
		RaiseError(FunctionName, TEXT("SoundWave must not be None"));
		return nullptr;
	}

	// The Waveform Editor doesn't register in restricted mode (UEFN), so its export isn't offered there either.
	if (FModuleManager::LoadModuleChecked<IAudioEditorModule>("AudioEditor").IsRestrictedMode())
	{
		RaiseError(FunctionName, TEXT("the Waveform Editor isn't available in this editor"));
		return nullptr;
	}

	if (!CheckCanReadAsset(FunctionName, SoundWave))
	{
		return nullptr;
	}

	if (SoundWave->IsA<USoundWaveProcedural>() || SoundWave->NumChannels == 0 || SoundWave->TotalSamples == 0)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("'%s' has no imported audio to export"), *ToDisplayPath(SoundWave)));
		return nullptr;
	}

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	const TSharedRef<FPathPermissionList>& CreatePermissions = AssetTools.GetAssetClassPathPermissionList(EAssetClassAction::CreateAsset);
	if (CreatePermissions->HasFiltering() && !CreatePermissions->PassesFilter(USoundWave::StaticClass()->GetClassPathName().ToString()))
	{
		RaiseError(FunctionName, TEXT("sound waves can't be created in this editor"));
		return nullptr;
	}

	FString InternalPackagePath;
	if (!CheckCanCreateAsset(FunctionName, PackagePath, AssetName, InternalPackagePath))
	{
		return nullptr;
	}

	FWaveformEditorWaveWriter WaveWriter(SoundWave);
	if (ChannelFormat == EWaveformExportChannelFormat::Mono)
	{
		WaveWriter.SetExportChannelsFormat(WaveformEditorWaveWriter::EChannelFormat::Mono);
	}
	else if (ChannelFormat == EWaveformExportChannelFormat::Stereo)
	{
		WaveWriter.SetExportChannelsFormat(WaveformEditorWaveWriter::EChannelFormat::Stereo);
	}

	Audio::TSampleBuffer<int16> Buffer = WaveWriter.GenerateSampleBuffer();
	if (Buffer.GetNumSamples() == 0)
	{
		RaiseError(FunctionName, FString::Printf(TEXT("couldn't read the imported audio of '%s'"), *ToDisplayPath(SoundWave)));
		return nullptr;
	}

	// The editor's export writes through FSoundWavePCMWriter, which caps the output at two channels.
	if (Buffer.GetNumChannels() > 2)
	{
		Buffer.MixBufferToChannels(2);
	}

	TArray<uint8> WaveFile;
	SerializeWaveFile(WaveFile, reinterpret_cast<const uint8*>(Buffer.GetData()), Buffer.GetNumSamples() * sizeof(int16), Buffer.GetNumChannels(), Buffer.GetSampleRate());

	// Using the source as the template copies its settings, as the editor's export does.
	UPackage* Package = CreatePackage(*(InternalPackagePath / AssetName));
	USoundWave* NewWave = NewObject<USoundWave>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional, SoundWave);
	NewWave->ResetInvalidTemplateArguments();
	NewWave->RawData.UpdatePayload(FSharedBuffer::Clone(WaveFile.GetData(), WaveFile.Num()));
	NewWave->Duration = static_cast<float>(Buffer.GetNumFrames()) / Buffer.GetSampleRate();
	NewWave->SetImportedSampleRate(Buffer.GetSampleRate());
	NewWave->SetSampleRate(Buffer.GetSampleRate());
	NewWave->NumChannels = Buffer.GetNumChannels();
	NewWave->TotalSamples = Buffer.GetNumFrames();
	NewWave->InvalidateCompressedData(true /* bFreeResources */);

	// The Markers transformation writes its cue points into the new data, shifted for any trim.
	NewWave->OverwriteSoundWaveDataWithTransformationData(SoundWave->Transformations);

	FAssetRegistryModule::AssetCreated(NewWave);
	NewWave->MarkPackageDirty();
	return NewWave;
}
