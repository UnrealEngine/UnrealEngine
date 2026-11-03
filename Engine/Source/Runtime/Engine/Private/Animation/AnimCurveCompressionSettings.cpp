// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimCurveCompressionSettings.h"
#include "Animation/AnimCompressionTypes.h"
#include "Animation/AnimCurveCompressionCodec.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimCurveCompressionSettings)

UAnimCurveCompressionSettings::UAnimCurveCompressionSettings(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UAnimCurveCompressionCodec* UAnimCurveCompressionSettings::GetCodec(const FString& Path)
{
#if PLATFORM_HTML5
	// UE 5.9 lane traps: the codec is null when its class is not in the build (a cooked ACL settings asset in a game
	// without ACLPlugin); the caller then logs "Failed to find curve compression codec" instead of reading through null
	if (Codec == nullptr)
	{
		return nullptr;
	}
#endif
	return Codec->GetCodec(Path);
}

#if WITH_EDITORONLY_DATA
void UAnimCurveCompressionSettings::GetPreloadDependencies(TArray<UObject*>& OutDeps)
{
	Super::GetPreloadDependencies(OutDeps);

	if (Codec != nullptr)
	{
		OutDeps.Add(Codec);
	}
}

bool UAnimCurveCompressionSettings::AreSettingsValid() const
{
	return Codec != nullptr && Codec->IsCodecValid();
}

bool UAnimCurveCompressionSettings::Compress(const FCompressibleAnimData& AnimSeq, FCompressedAnimSequence& OutCompressedData) const
{
	if (Codec == nullptr || !AreSettingsValid())
	{
		return false;
	}

	FAnimCurveCompressionResult CompressionResult;
	bool Success = Codec->Compress(AnimSeq, CompressionResult);
	if (Success)
	{
		OutCompressedData.CompressedCurveByteStream = CompressionResult.CompressedBytes;
		OutCompressedData.CurveCompressionCodec = CompressionResult.Codec;
	}

	return Success;
}

void UAnimCurveCompressionSettings::PopulateDDCKey(FArchive& Ar)
{
	if (Codec)
	{
		Codec->PopulateDDCKey(Ar);
	}
	else
	{
		static FString NoCodecString("<Missing Codec>");
		Ar << NoCodecString;
	}
}

#endif

