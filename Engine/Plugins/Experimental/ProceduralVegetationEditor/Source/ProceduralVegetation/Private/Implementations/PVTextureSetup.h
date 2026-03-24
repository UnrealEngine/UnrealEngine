// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphBuilder.h"
#include "TextureResource.h"
#include "DataTypes/PVTextureSetupData.h"
#include "Params/PVTextureSetupParams.h"

class UTexture2D;
class UTexture;
class UTextureRenderTarget2D;
class UMaterialInterface;

struct FPVTextureSetupImplementation
{
	static TArray<FString> GetChannels(const TArray<FPVTextureGenerationParams>& Array);
	static UTexture* CreateTexture(int Width, int Height, bool bCanCreateUAV, FName Name);
	static TMap<FString, TObjectPtr<UTexture>> CreateTextures(int32 Resolution, const TArray<FString>& ChannelNames, const FString& AssetNamePrefix, bool bVirtualTextureStreaming);
	static FRHITexture* GetRHITexture(UTexture* Texture);
	static FRDGTextureSRVRef GetTextureSRVRef(FRDGBuilder& GraphBuilder, UTexture* InputTexture, const TCHAR* Name);
	static FRDGTextureUAVRef GetTextureUAVRef(FRDGBuilder& GraphBuilder, UTexture* Texture, const TCHAR* Name);

	static void DilationPass(FRDGBuilder& GraphBuilder, float DilationFactor, float TileX, float TileY, UTexture* InputTexture, UTexture* OutputTexture);
	static void ScaleAndCombineTexturePass(FRDGBuilder& GraphBuilder, UTexture* TargetTexture, UTexture* InputTexture, const float WidthRatio, const float OffsetX,
	                            const FPVTextureGenerationParams& Generation);
	static void AddChannelTextureToTextureSet(const float InOffsetX, const FPVTextureGenerationParams& Generation, const FPVTextureChannelParams& Channel, UTexture* Texture);
	static void AddGenerationIntoChannel(const FString& ChannelName, UTexture* Texture, const FPVTextureSetupParams& Params);
	static void AddGenerationIntoChannel(const TMap<FString, TObjectPtr<UTexture>>& Map, const FPVTextureSetupParams& Params);
	
	static FString NormalizeString(FString InString);
	static EPVTextureChannel GetTextureChannelFromString(const FString& InString);
	static TObjectPtr<UTexture>  GetChannelTextureForMaterialParam(FPVTextureSetupInfo& TextureSetupInfo, FString MaterialParamName);
	static void SetupMaterial(TObjectPtr<UMaterialInterface> Material, FPVTextureSetupInfo& TextureSetupInfo);
	static void CreateTrimSheetTexture( FPVTextureSetupParams& Params, FPVTextureSetupInfo& TextureSetupInfo);
	static UTexture2D* ConvertRenderTargetToTexture2D(UTextureRenderTarget2D* InRenderTarget, const FString& Path, FString& OutError);
};
