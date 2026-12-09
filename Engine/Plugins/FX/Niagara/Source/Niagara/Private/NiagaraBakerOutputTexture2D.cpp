// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraBakerOutputTexture2D.h"
#include "NiagaraBakerSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraBakerOutputTexture2D)

#define LOCTEXT_NAMESPACE "NiagaraBakerOutputTexture2D"

bool UNiagaraBakerOutputTexture2D::Equals(const UNiagaraBakerOutput& OtherBase) const
{
	const UNiagaraBakerOutputTexture2D& Other = *CastChecked<UNiagaraBakerOutputTexture2D>(&OtherBase);
	return
		Super::Equals(Other) &&
		SourceBinding.SourceName == Other.SourceBinding.SourceName &&
		bGenerateAtlas == Other.bGenerateAtlas &&
		bGenerateFrames == Other.bGenerateFrames &&
		bExportFrames == Other.bExportFrames &&
		FrameSize == Other.FrameSize &&
		AtlasTextureSize == Other.AtlasTextureSize;
}

void UNiagaraBakerOutputTexture2D::PostInitProperties()
{
	Super::PostInitProperties();

	if ( UNiagaraBakerSettings* BakerSettings = GetTypedOuter<UNiagaraBakerSettings>() )
	{
		const FIntPoint FramesPerDimension = BakerSettings->GetFramesPerDimension();
		AtlasTextureSize.X = FrameSize.X * FramesPerDimension.X;
		AtlasTextureSize.Y = FrameSize.Y * FramesPerDimension.Y;
	}
}

#if WITH_EDITOR
FString UNiagaraBakerOutputTexture2D::MakeOutputName() const
{
	return FString::Printf(TEXT("Texture2D_%d"), GetFName().GetNumber());
}

void UNiagaraBakerOutputTexture2D::FindWarnings(TArray<FText>& OutWarnings) const
{
	if ( bGenerateAtlas )
	{
		if (const UNiagaraBakerSettings* BakerSettings = GetTypedOuter<UNiagaraBakerSettings>())
		{
			const FIntPoint FramesPerDimension = BakerSettings->GetFramesPerDimension();
			const FIntPoint ExpectedAtlasSize(FrameSize.X * FramesPerDimension.X, FrameSize.Y * FramesPerDimension.Y);
			if ( (AtlasTextureSize.X != ExpectedAtlasSize.X) || (AtlasTextureSize.Y != ExpectedAtlasSize.Y) )
			{
				OutWarnings.Emplace(
					FText::Format(LOCTEXT("TextureSizeWarningFormat", "Output '{0}' expect atlas size ({1} x {2}) does not match atlas size ({3} x {4}), this can result in jitter on the flipbook if not taken into account"),
					FText::FromString(OutputName),
					ExpectedAtlasSize.X, ExpectedAtlasSize.Y,
					AtlasTextureSize.X, AtlasTextureSize.Y
				));
			}
		}
	}
}

void UNiagaraBakerOutputTexture2D::ApplyAtlasLayout(const UNiagaraBakerSettings& BakerSettings)
{
	FrameSize.X = FMath::Max(FrameSize.X, 1);
	FrameSize.Y = FMath::Max(FrameSize.Y, 1);
	AtlasTextureSize = FrameSize * BakerSettings.GetFramesPerDimension();
}
#endif

#if WITH_EDITORONLY_DATA
void UNiagaraBakerOutputTexture2D::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	UNiagaraBakerSettings* Settings = GetTypedOuter<UNiagaraBakerSettings>();
	if ( !ensure(Settings) )
	{
		return;
	}

	const FName PropertyName = PropertyChangedEvent.Property ? PropertyChangedEvent.Property->GetFName() : NAME_None;
	const FName MemberPropertyName = PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty->GetFName() : NAME_None;

	if ( MemberPropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraBakerOutputTexture2D, FrameSize) ||
		 PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraBakerSettings, FramesPerDimension) ||
		 PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraBakerSettings, bOverrideFramesPerDimension) ||
		 PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraBakerSettings, NumFrames) )
	{
		ApplyAtlasLayout(*Settings);
	}
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraBakerOutputTexture2D, AtlasTextureSize))
	{
		const FIntPoint FramesPerDimension = Settings->GetFramesPerDimension();
		FrameSize.X = FMath::DivideAndRoundDown(FMath::Max(AtlasTextureSize.X, 1), FramesPerDimension.X);
		FrameSize.Y = FMath::DivideAndRoundDown(FMath::Max(AtlasTextureSize.Y, 1), FramesPerDimension.Y);
		ApplyAtlasLayout(*Settings);
	}
}
#endif

#undef LOCTEXT_NAMESPACE

