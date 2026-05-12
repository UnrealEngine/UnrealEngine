// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "RenderGraphBuilder.h"
#include "TextureResource.h"
#include "DataTypes/PVTrunkTextureSetupData.h"
#include "Materials/MaterialInstance.h"
#include "PVTrunkTextureSetupParams.generated.h"

UENUM()
enum class EPVTrunkTextureSetupMode : uint8
{
	TextureCreate UMETA(DisplayName="Texture Create"),
	TextureLoad   UMETA(DisplayName="Texture Load"),
};

UENUM()
enum class EPVTextureResolution
{
	Resolution512 = 512 UMETA(DisplayName = "512 x 512"),
	Resolution1024 = 1024 UMETA(DisplayName = "1024 x 1024"),
	Resolution2048 = 2048 UMETA(DisplayName = "2048 x 2048"),
	Resolution4096 = 4096 UMETA(DisplayName = "4096 x 4096"),
	Resolution8192 = 8192 UMETA(DisplayName = "8192 x 8192"),
	Resolution16384 = 16384 UMETA(DisplayName = "16384 x 16384"),
};

USTRUCT()
struct FPVTextureChannelParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=Channel)
	EPVTextureChannel Channel = EPVTextureChannel::BaseColor;

	UPROPERTY(EditAnywhere, Category=Channel, meta=(EditCondition="Channel == EPVTextureChannel::Custom"))
	FString ChannelName;

	UPROPERTY(EditAnywhere, Category= Channel, meta = (AllowPrivateAccess = true, FilePathFilter = "Image Files (*.png;*.PNG;*.jpg;*.jpeg;*.exr;)|*.png;*.PNG;*.jpg;*.jpeg;*.exr;"))
	FFilePath TextureFilePath;

	UPROPERTY(VisibleAnywhere, Category=Channel)
	TObjectPtr<UTexture> Texture;

	float WidthRatio = 1.0;

	void LoadTexture();
	
	void ResetTexture();

	FString GetChannelName() const;
};

USTRUCT()
struct FPVTextureGenerationParams
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category= Generation)
	float Dilation = 0.1f;

	UPROPERTY(EditAnywhere, Category= Generation)
	float XScale = 1.0f;

	UPROPERTY(EditAnywhere, Category= Generation)
	float BaseTileX = 1.0f;

	UPROPERTY(EditAnywhere, Category= Generation)
	float BaseTileY = 1.0f;

	UPROPERTY( EditAnywhere, Category= Generation)
	TArray<FPVTextureChannelParams> Channels;

	void LoadChannelTexture(int ChannelIndex);

	TArray<FString> GetChannelNames();

	const FPVTextureChannelParams* GetChannel(const FString& Name);

	float GetWidthRatio() const;
	
	bool IsWidthRatioSame() const;
};

USTRUCT()
struct FPVTrunkTextureSetupParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category=TrunkTextureSetup, meta=(Tooltip="Texture Create: configure and bake textures to disk.\nTexture Load: use previously baked textures from the bake folder."))
	EPVTrunkTextureSetupMode Mode = EPVTrunkTextureSetupMode::TextureCreate;

	UPROPERTY(EditAnywhere, Category= "Baked Textures")
	FString AssetNamePrefix;

	UPROPERTY(EditAnywhere, Category= "Baked Textures", meta=(ContentDir, RelativeToGameDir, ToolTip="Select a folder from content browser to save the baked textures."))
	FDirectoryPath BakeTextureFolder;

	UPROPERTY(EditAnywhere, Category= "Baked Textures", meta=(EditCondition="Mode == EPVTrunkTextureSetupMode::TextureCreate", EditConditionHides))
	bool bVirtualTexture = false;

	UPROPERTY(EditAnywhere, Category= NoCategory)
	TObjectPtr<UMaterialInstance> Material;

	UPROPERTY(EditAnywhere, Category=TrunkTextureSetup, meta=(EditCondition="Mode == EPVTrunkTextureSetupMode::TextureCreate", EditConditionHides))
	EPVTextureChannel PreviewChannel = EPVTextureChannel::BaseColor;

	UPROPERTY(EditAnywhere, Category=TrunkTextureSetup, meta=(EditCondition="Mode == EPVTrunkTextureSetupMode::TextureCreate", EditConditionHides))
	EPVTextureResolution Resolution = EPVTextureResolution::Resolution1024;

	UPROPERTY(EditAnywhere, Category=TrunkTextureSetup, meta=(EditCondition="Mode == EPVTrunkTextureSetupMode::TextureCreate", EditConditionHides))
	TArray<FPVTextureGenerationParams> Generations;

	void LoadGenerationChannelTexture(int GenerationIndex, int ChannelIndex);

	float GetWidthRatio(FPVTextureGenerationParams Generation) const;
	
	bool IsWidthRatioSame(FPVTextureGenerationParams Generation) const;
};
