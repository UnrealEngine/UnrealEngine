// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundBase.h"
#include "AssetDefinitionDefault.h"
#include "ContentBrowserMenuContexts.h"

#include "AssetDefinition_SoundBase.generated.h"

#define UE_API AUDIOEDITOR_API

namespace UE::AudioEditor
{
	AUDIOEDITOR_API void StopSound();
	
	AUDIOEDITOR_API void PlaySound(USoundBase* Sound);
	
	AUDIOEDITOR_API bool IsSoundPlaying(USoundBase* Sound);
	AUDIOEDITOR_API bool IsSoundPlaying(const FAssetData& AssetData);
}

UCLASS(MinimalAPI)
class UAssetDefinition_SoundBase : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	// UAssetDefinition Begin
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_SoundBase", "Sound Base"); }
	virtual FLinearColor GetAssetColor() const override { return FLinearColor(FColor(97, 85, 212)); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return USoundBase::StaticClass(); }
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override
	{
		static const auto Categories = { EAssetCategoryPaths::Audio };
		return Categories;
	}
	UE_API virtual TSharedPtr<SWidget> GetThumbnailOverlay(const FAssetData& InAssetData) const override;
	UE_API virtual bool GetThumbnailActionOverlay(const FAssetData& InAssetData, FAssetActionThumbnailOverlayInfo& OutActionOverlayInfo) const override;
	UE_API virtual EAssetCommandResult ActivateAssets(const FAssetActivateArgs& ActivateArgs) const override;
	UE_API virtual void GetAssetActionButtonExtensions(const FAssetData& InAssetData, TArray<FAssetButtonActionExtension>& OutExtensions) const override;
	// UAssetDefinition End

	// Menu Extension statics
	static UE_API void ExecutePlaySound(const FToolMenuContext& InContext);
	static UE_API void ExecuteStopSound(const FToolMenuContext& InContext);
	static UE_API bool CanExecutePlayCommand(const FToolMenuContext& InContext);
	static UE_API ECheckBoxState IsActionCheckedMute(const FToolMenuContext& InContext);
	static UE_API ECheckBoxState IsActionCheckedSolo(const FToolMenuContext& InContext);
	static UE_API void ExecuteMuteSound(const FToolMenuContext& InContext);
	static UE_API void ExecuteSoloSound(const FToolMenuContext& InContext);
	static UE_API void ExecuteClearMutesAndSolos(const FToolMenuContext& InContext);
	static UE_API bool CanExecuteMuteCommand(const FToolMenuContext& InContext);
	static UE_API bool CanExecuteSoloCommand(const FToolMenuContext& InContext);
	static UE_API bool CanExecuteClearMutesAndSolos(const FToolMenuContext& InContext);
	static UE_API bool IsPlayingContextAsset(const FToolMenuContext& InContext, bool bMustMatchContext);
	static UE_API const USoundBase* GetPlayingSound();

	// Asset definition static utilities
	static UE_API TSharedPtr<SWidget> GetSoundBaseThumbnailOverlay(const FAssetData& InAssetData, TFunction<FReply()>&& OnClicked);
	static UE_API void GetSoundBaseAssetActionButtonExtensions(const FAssetData& InAssetData, TArray<FAssetButtonActionExtension>& OutExtensions);
	static UE_API EAssetCommandResult ActivateSoundBase(const FAssetActivateArgs& ActivateArgs);
};

#undef UE_API
