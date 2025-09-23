// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Blueprint/UserWidget.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

#include "SubtitleTextBlock.generated.h"

class UBorder;
class UTextBlock;

UCLASS(Abstract, BlueprintType, Blueprintable, meta=( DontUseGenericSpawnObject="True", DisableNativeTick), MinimalAPI)
class USubtitleTextBlock : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeConstruct() override;

private:
	// Subtitle Text Blocks
	UPROPERTY(EditDefaultsOnly, Category = "Subtitles", meta = (BindWidget))
	TObjectPtr<UTextBlock> DialogSubtitleBlock;

	UPROPERTY(EditDefaultsOnly, Category = "Subtitles", meta = (BindWidget))
	TObjectPtr<UTextBlock> CaptionSubtitleBlock;

	UPROPERTY(EditDefaultsOnly, Category = "Subtitles", meta = (BindWidget))
	TObjectPtr<UTextBlock> DescriptionSubtitleBlock;

	// Borders to the text blocks
	UPROPERTY(EditDefaultsOnly, Category = "SubtitleBorders", meta = (BindWidget))
	TObjectPtr<UBorder> DialogBorder;

	UPROPERTY(EditDefaultsOnly, Category = "SubtitleBorders", meta = (BindWidget))
	TObjectPtr<UBorder> CaptionBorder;

	UPROPERTY(EditDefaultsOnly, Category = "SubtitleBorders", meta = (BindWidget))
	TObjectPtr<UBorder> DescriptionBorder;
public:
	void StartDisplayingSubtitle(const FSubtitleAssetData& Subtitle);
	void StopDisplayingSubtitle(const ESubtitleType SubtitleType);
};