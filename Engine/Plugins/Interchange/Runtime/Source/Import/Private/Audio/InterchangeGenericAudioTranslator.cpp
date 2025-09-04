// Copyright Epic Games, Inc. All Rights Reserved.
#include "Audio/InterchangeGenericAudioTranslator.h"
#include "InterchangeAudioSoundWaveNode.h"
#include "HAL/IConsoleManager.h"

#define LOCTEXT_NAMESPACE "InterchangeGenericAudioTranslator"

// TODO: This should be revisited when the code will 
// rely on the common Audio File Import Utils used by both the Sound Factory and Interchange.
#ifndef WITH_SNDFILE_IO
	#define WITH_SNDFILE_IO 0
#endif

static bool GInterchangeEnableAudio = false;
static FAutoConsoleVariableRef CCvarInterchangeEnableAudioSupport(
	TEXT("Interchange.FeatureFlags.Import.Audio"),
	GInterchangeEnableAudio,
	TEXT("Enable or disable support of Audio with Interchange. Disabled by default."),
	ECVF_Default);

TArray<FString> UInterchangeGenericAudioTranslator::GetSupportedFormats() const
{
	TArray<FString> Formats;

	if (GInterchangeEnableAudio)
	{
#if WITH_SNDFILE_IO
		Formats.Add(TEXT("aif;Audio Interchange File"));
		Formats.Add(TEXT("aiff;Audio Interchange File Format"));
		Formats.Add(TEXT("ogg;OGG Vorbis bitstream format "));
		Formats.Add(TEXT("flac;Free Lossless Audio Codec"));
		Formats.Add(TEXT("opus;OGG OPUS bitstream format"));
		Formats.Add(TEXT("mp3;MPEG Layer 3 Audio"));
#endif // WITH_SNDFILE_IO
		Formats.Add(TEXT("wav;Wave Audio File"));
	}
	return Formats;
}

EInterchangeTranslatorAssetType UInterchangeGenericAudioTranslator::GetSupportedAssetTypes() const
{
	return EInterchangeTranslatorAssetType::Sounds;
}

bool UInterchangeGenericAudioTranslator::Translate(UInterchangeBaseNodeContainer& BaseNodeContainer) const
{
	FString Filename = SourceData->GetFilename();
	FPaths::NormalizeFilename(Filename);
	if (!FPaths::FileExists(Filename))
	{
		LogError(
			FText::Format(
				LOCTEXT("InterchangeGenericAudioTranslator_Translate_FileNotFound", "Filepath {0} doesn't exist"), 
				FText::FromString(Filename)
			)
		);

		return false;
	}

	UInterchangeAudioSoundWaveNode* SoundWaveNode = UInterchangeAudioSoundWaveNode::Create(BaseNodeContainer, FPaths::GetBaseFilename(Filename));
	SoundWaveNode->SetPayloadKey(Filename);

	return true;
}

void UInterchangeGenericAudioTranslator::LogError(FText&& ErrorText) const
{
	if (UInterchangeResultError_Generic* Result = AddMessage<UInterchangeResultError_Generic>())
	{
		Result->AssetType = GetClass();

		if (SourceData)
		{
			const FString Filename = SourceData->GetFilename();
			Result->SourceAssetName = Filename;
			Result->InterchangeKey = FPaths::GetBaseFilename(Filename);
		}
		else
		{
			Result->InterchangeKey = TEXT("Undefined");
		}

		Result->Text = MoveTemp(ErrorText);
	}
}

void UInterchangeGenericAudioTranslator::LogWarning(FText&& WarningText) const
{
	if (UInterchangeResultWarning_Generic* Result = AddMessage<UInterchangeResultWarning_Generic>())
	{
		Result->AssetType = GetClass();

		if (SourceData)
		{
			const FString Filename = SourceData->GetFilename();
			Result->SourceAssetName = Filename;
			Result->InterchangeKey = FPaths::GetBaseFilename(Filename);
		}
		else
		{
			Result->InterchangeKey = TEXT("Undefined");
		}

		Result->Text = MoveTemp(WarningText);
	}
}

#undef LOCTEXT_NAMESPACE