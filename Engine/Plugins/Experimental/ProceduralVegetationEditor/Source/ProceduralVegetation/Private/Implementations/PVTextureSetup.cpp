// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVTextureSetup.h"
#include "ImageUtils.h"
#include "PVTextureSetupCS.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIStaticStates.h"
#include "TextureResource.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Helpers/PVUtilities.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "UObject/SavePackage.h"
#include "Params//PVTextureSetupParams.h"

#define LOCTEXT_NAMESPACE "PVTextureSetup"

IMPLEMENT_GLOBAL_SHADER(FPVTextureSetupDilationCS, "/Plugins/Experimental/ProceduralVegetationEditor/PVTextureSetupCS.usf", "DilationCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FPVTextureSetupScaleCS, "/Plugins/Experimental/ProceduralVegetationEditor/PVTextureSetupCS.usf", "ScaleCS", SF_Compute);

TArray<FString> FPVTextureSetupImplementation::GetChannels(const TArray<FPVTextureGenerationParams>& Array)
{
	TArray<FString> Channels;

	for (auto Generation : Array)
	{
		for (auto Channel : Generation.GetChannelNames())
		{
			Channels.AddUnique(Channel);
		}
	}
	return Channels;
}

UTexture* FPVTextureSetupImplementation::CreateTexture(int Width, int Height, bool bCanCreateUAV, FName Name)
{
	UTextureRenderTarget2D* RenderTargetTexture = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), Name);
	RenderTargetTexture->ClearColor = FColor::Black;
	RenderTargetTexture->bCanCreateUAV = bCanCreateUAV;
	RenderTargetTexture->bSupportsUAV = bCanCreateUAV;
	RenderTargetTexture->InitAutoFormat(Width, Height);
	RenderTargetTexture->UpdateResourceImmediate(true);
	
	return RenderTargetTexture;
}

TMap<FString, TObjectPtr<UTexture>> FPVTextureSetupImplementation::CreateTextures(int32 Resolution,const TArray<FString>& ChannelNames, const FString& AssetNamePrefix, bool bVirtualTextureStreaming)
{
	TMap<FString, TObjectPtr<UTexture>> TextureSet;
	for (const auto& ChannelName : ChannelNames)
	{
		FString Name = AssetNamePrefix + ChannelName;
		UTexture* Texture = CreateTexture(Resolution, Resolution, true, FName(Name));
		Texture->VirtualTextureStreaming = bVirtualTextureStreaming;
		TextureSet.Add(ChannelName, Texture);
	}
	return TextureSet;
}

FRHITexture* FPVTextureSetupImplementation::GetRHITexture(UTexture* Texture)
{
	if (UTextureRenderTarget2D* RenderTarget = Cast<UTextureRenderTarget2D>(Texture))
	{
		const FTextureRenderTargetResource* Resource = RenderTarget->GetRenderTargetResource();//>GetResource();
		if (!Resource)
		{
			return nullptr;
		}
	
		return Resource->GetRenderTargetTexture();
	}

	const FTextureResource* Resource = Texture->GetResource();
	if (!Resource)
	{
		return nullptr;
	}

	return Resource->GetTexture2DRHI();
}

FRDGTextureSRVRef FPVTextureSetupImplementation::GetTextureSRVRef(FRDGBuilder& GraphBuilder,UTexture* InputTexture,const TCHAR* Name)
{
	FRHITexture* RHITexture = GetRHITexture(InputTexture);
	TRefCountPtr<IPooledRenderTarget> InputRenderTarget = CreateRenderTarget(RHITexture, Name);
	FRDGTextureRef InputTextureRef = GraphBuilder.RegisterExternalTexture(InputRenderTarget);
	
	FRDGTextureSRVRef InputTextureSRV = GraphBuilder.CreateSRV(FRDGTextureSRVDesc::CreateForMipLevel(InputTextureRef, 0));
	return InputTextureSRV;
}

FRDGTextureUAVRef FPVTextureSetupImplementation::GetTextureUAVRef(FRDGBuilder& GraphBuilder,UTexture* Texture,const TCHAR* Name)
{
	FRHITexture* RHITexture = GetRHITexture(Texture);
	
	TRefCountPtr<IPooledRenderTarget> RenderTarget = CreateRenderTarget(RHITexture, Name);
	
	FRDGTextureRef TextureRDGRef = GraphBuilder.RegisterExternalTexture(RenderTarget);
	FRDGTextureUAVDesc Descriptor(TextureRDGRef);
	Descriptor.MipLevel = 0;
	
	FRDGTextureUAVRef TextureUAV = GraphBuilder.CreateUAV(Descriptor);
	return TextureUAV;
}

void FPVTextureSetupImplementation::DilationPass(FRDGBuilder& GraphBuilder, float DilationFactor, float TileX, float TileY, UTexture* InputTexture, UTexture* OutputTexture)
{
	float ScaleX = 1.0 - (DilationFactor * 2.0);
	
	FRDGTextureSRVRef InputTextureSRV = GetTextureSRVRef(GraphBuilder, InputTexture, TEXT("PVDilationInputTexture"));
	FRDGTextureUAVRef RWOutputTextureUAV = GetTextureUAVRef(GraphBuilder, OutputTexture, TEXT("PVDilationOutputTexture"));
		
	FPVTextureSetupDilationCS::FParameters* Params = GraphBuilder.AllocParameters<FPVTextureSetupDilationCS::FParameters>();
	Params->OffsetX = DilationFactor;
	Params->ScaleX = ScaleX;
	Params->TileX = TileX;
	Params->TileY = TileY;
	Params->Source = InputTextureSRV;
	Params->SourceSampler = TStaticSamplerState<SF_Bilinear, AM_Wrap, AM_Wrap>::GetRHI();
	Params->Target = RWOutputTextureUAV;
	Params->TargetSize = FIntPoint(OutputTexture->GetSurfaceWidth(), OutputTexture->GetSurfaceHeight());
	TShaderMapRef<FPVTextureSetupDilationCS> PVTextureSetupDilationCS(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(Params->TargetSize, FIntPoint(8,8));
	//FIntVector DispatchCount(FMath::DivideAndRoundUp(Params->TargetSize.X, 8),FMath::DivideAndRoundUp(Params->TargetSize.Y, 8),1);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PVDilation"), PVTextureSetupDilationCS, Params, GroupCount);
	
}

void FPVTextureSetupImplementation::ScaleAndCombineTexturePass(FRDGBuilder& GraphBuilder, UTexture* TargetTexture, UTexture* InputTexture, const float WidthRatio, const float OffsetX, const FPVTextureGenerationParams& Generation)
{
	FRDGTextureSRVRef InputTextureSRV = GetTextureSRVRef(GraphBuilder, InputTexture, TEXT("PVDilationInputTexture"));
	FRDGTextureUAVRef RWOutputTextureUAV = GetTextureUAVRef(GraphBuilder, Cast<UTextureRenderTarget2D>(TargetTexture), TEXT("PVTrimSheetTexture"));
		
	FPVTextureSetupScaleCS::FParameters* Params = GraphBuilder.AllocParameters<FPVTextureSetupScaleCS::FParameters>();
	Params->OffsetX = OffsetX;
	Params->ScaleX = Generation.XScale / WidthRatio;
	Params->TileX = Generation.BaseTileX;
	Params->TileY = Generation.BaseTileY;
	Params->Source = InputTextureSRV;
	Params->SourceSampler = TStaticSamplerState<SF_Bilinear>::GetRHI();
	Params->Target = RWOutputTextureUAV;
	Params->TargetSize = FIntPoint(TargetTexture->GetSurfaceWidth(), TargetTexture->GetSurfaceHeight());
	TShaderMapRef<FPVTextureSetupScaleCS> PVTextureSetupScaleCS(GetGlobalShaderMap(GMaxRHIShaderPlatform));

	const FIntVector GroupCount = FComputeShaderUtils::GetGroupCount(Params->TargetSize, FIntPoint(8,8));
	//FIntVector DispatchCount(FMath::DivideAndRoundUp(Params->TargetSize.X, 8),FMath::DivideAndRoundUp(Params->TargetSize.Y, 8),1);
	FComputeShaderUtils::AddPass(GraphBuilder, RDG_EVENT_NAME("PVScale"), PVTextureSetupScaleCS, Params, GroupCount);
}

void FPVTextureSetupImplementation::AddChannelTextureToTextureSet(const float InOffsetX, const FPVTextureGenerationParams& Generation, const FPVTextureChannelParams& Channel, UTexture* Texture)
{
	UTexture* ChannelTexture = Channel.Texture;
	UTexture* DilatedTexture = CreateTexture(ChannelTexture->GetSurfaceWidth(), ChannelTexture->GetSurfaceHeight(), true, NAME_None);
	
	ENQUEUE_RENDER_COMMAND(RunPVScaleAndCombinePass)
	([ &Generation, &InOffsetX, ChannelTexture, DilatedTexture, Texture](FRHICommandListImmediate& RHICmdList)
	{
		FRDGBuilder GraphBuilder(RHICmdList);
		float WidthRatio = ChannelTexture->GetSurfaceWidth() > 0 ? static_cast<float>(ChannelTexture->GetSurfaceHeight() / static_cast<float>(ChannelTexture->GetSurfaceWidth())) : 1.0;
		DilationPass(GraphBuilder, Generation.Dilation, Generation.BaseTileX, Generation.BaseTileY, ChannelTexture, DilatedTexture);
		ScaleAndCombineTexturePass(GraphBuilder, Texture, DilatedTexture, WidthRatio, InOffsetX, Generation);
		GraphBuilder.Execute();
	});

	FlushRenderingCommands();
}

void FPVTextureSetupImplementation::AddGenerationIntoChannel(const FString& ChannelName, UTexture* Texture, const FPVTextureSetupParams& Params)
{
	float XOffset = 0.0f;
	for (auto Generation : Params.Generations)
	{
		//Get the Channel with name
		if (const FPVTextureChannelParams* Channel = Generation.GetChannel(ChannelName))
		{
			if (Channel->Texture != nullptr)
			{
				AddChannelTextureToTextureSet(XOffset, Generation, *Channel, Texture);
				XOffset += Generation.XScale / Channel->WidthRatio;
			}
		}
	}
}

void FPVTextureSetupImplementation::AddGenerationIntoChannel(const TMap<FString, TObjectPtr<UTexture>>& Map,
	const FPVTextureSetupParams& Params)
{
	for (auto Pair : Map)
	{
		AddGenerationIntoChannel(Pair.Key, Pair.Value, Params);
	}
}


FString FPVTextureSetupImplementation::NormalizeString(FString InString)
{
	InString = InString.ToLower();
	InString.ReplaceInline(TEXT(" "), TEXT(""));
	InString.ReplaceInline(TEXT("_"), TEXT(""));
	InString.ReplaceInline(TEXT("-"), TEXT(""));
	return InString;
}

EPVTextureChannel FPVTextureSetupImplementation::GetTextureChannelFromString(const FString& InString)
{
	FString NormalizedString = NormalizeString(InString);

	static TArray<FString> BaseColorNames = {"basecolor", "albedo", "alb", "diffuse", "col", "color"};
	static TArray<FString> AONames = {"ao", "ambientocclusion", "occlusion", "occ"};
	static TArray<FString> NormalNames = {"normal", "norm", "nor"};
	static TArray<FString> DisplacementNames = {"displacement", "disp", "height"};
	static TArray<FString> BumpNames = {"bump", "bum"};
	static TArray<FString> CavityNames = {"cavity", "cav"};
	static TArray<FString> GlossNames = {"gloss", "gls"};
	static TArray<FString> RoughnessNames = {"roughness", "rough"};
	static TArray<FString> SpecularNames = {"specular", "spec"};
	
	if (BaseColorNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::BaseColor;
	}
	else if (AONames.Contains(NormalizedString))
	{
		return EPVTextureChannel::AO;
	}
	else if (NormalNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Normal;
	}
	else if (DisplacementNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Displacement;
	}
	else if (BumpNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Bump;
	}
	else if (CavityNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Cavity;
	}
	else if (GlossNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Gloss;
	}
	else if (RoughnessNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Roughness;
	}
	else if (SpecularNames.Contains(NormalizedString))
	{
		return EPVTextureChannel::Specular;
	}

	return EPVTextureChannel::Custom;
}

TObjectPtr<UTexture> FPVTextureSetupImplementation::GetChannelTextureForMaterialParam(FPVTextureSetupInfo& TextureSetupInfo, const FString MaterialParamName)
{
	EPVTextureChannel Channel = GetTextureChannelFromString(MaterialParamName);
	FString ChannelName = StaticEnum<EPVTextureChannel>()->GetNameStringByValue((int64)Channel);

	if (TextureSetupInfo.Channels.Contains(ChannelName))
	{
		return TextureSetupInfo.Channels[ChannelName];
	}
	else if (TextureSetupInfo.Channels.Contains(MaterialParamName))
	{
		return TextureSetupInfo.Channels[MaterialParamName];
	}

	return nullptr;
}

void FPVTextureSetupImplementation::SetupMaterial(TObjectPtr<UMaterialInterface> Material, FPVTextureSetupInfo& TextureSetupInfo)
{
	TObjectPtr<UMaterialInstanceConstant> MaterialInstance = Cast<UMaterialInstanceConstant>(Material);
	if (MaterialInstance)
	{
#if WITH_EDITOR
		MaterialInstance->Modify();
		TArray<FMaterialParameterInfo> Infos;
		TArray<FGuid> Guids;
		MaterialInstance->GetAllTextureParameterInfo(Infos, Guids);

		for (auto Info : Infos)
		{
			UTexture* Texture = GetChannelTextureForMaterialParam(TextureSetupInfo, Info.Name.ToString());
			if (Texture)
			{
				MaterialInstance->SetTextureParameterValueEditorOnly(Info, Texture);
			}
		}

		bool bDirty = MaterialInstance->MarkPackageDirty();
		FPropertyChangedEvent EmptyPropertyUpdateStruct(NULL);
		MaterialInstance->PostEditChangeProperty(EmptyPropertyUpdateStruct);
#endif
	}
	
	TextureSetupInfo.Material = Material;
}

void FPVTextureSetupImplementation::CreateTrimSheetTexture( FPVTextureSetupParams& Params, FPVTextureSetupInfo& TextureSetupInfo)
{
	TextureSetupInfo.Channels.Empty();
	TextureSetupInfo.GenerationUVs.Empty();
	//Create one texture per Channel with given Resolution
	int32 Resolution = static_cast<int32>(Params.Resolution);
	TArray<FString> Channels = GetChannels(Params.Generations);

	TMap<FString, TObjectPtr<UTexture>> TextureSet = CreateTextures(Resolution, Channels, Params.AssetNamePrefix, Params.bVirtualTexture);
	AddGenerationIntoChannel(TextureSet, Params);

	float PreviousOffsetX = 0.0f;
	for (auto Generation : Params.Generations)
	{
		float Scale = Generation.XScale / Params.GetWidthRatio(Generation);
		FPVGenerationUVRange UV;
		float DilationFactor = (Generation.Dilation * Scale);
		UV.OffsetXStart = PreviousOffsetX + DilationFactor;
		UV.OffsetXEnd = PreviousOffsetX + (Scale - DilationFactor);
		UV.DilationFactor = DilationFactor;
		TextureSetupInfo.GenerationUVs.Add(UV);
		PreviousOffsetX += Scale;
	}
	
	TextureSetupInfo.Channels = MoveTemp(TextureSet);
	TextureSetupInfo.Resolution = Resolution;

	SetupMaterial(Params.Material, TextureSetupInfo);

	TextureSetupInfo.PreviewChannelName = StaticEnum<EPVTextureChannel>()->GetNameStringByValue((int64)Params.PreviewChannel);
}

UTexture2D* FPVTextureSetupImplementation::ConvertRenderTargetToTexture2D(UTextureRenderTarget2D* InRenderTarget, const FString& Path, FString& OutError)
{
	if (!InRenderTarget)
	{
		OutError = "Cannot convert a null render target to a Texture2D.";
		return nullptr;
	}
	
#if WITH_EDITOR
	FString AssetName = InRenderTarget->GetName();
	FString PackageName = Path / AssetName;
	FString ObjectPath = PackageName + TEXT(".") + AssetName;

	if (!PV::Utilities::ValidateAssetPathAndName(AssetName, Path, UTexture2D::StaticClass(), OutError))
	{
		return nullptr;
	}

	UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, ObjectPath);
	UPackage* Package = nullptr;

	if (Texture)
	{
		Package = Texture->GetPackage();
	}
	else
	{
		Package = CreatePackage(*PackageName);
		Texture = NewObject<UTexture2D>(Package, FName(AssetName), RF_Public | RF_Standalone);
		FAssetRegistryModule::AssetCreated(Texture);
	}
	
	if (!InRenderTarget->UpdateTexture(Texture))
	{
		return Texture;
	}
	
	Texture->Modify();
	Texture->VirtualTextureStreaming = InRenderTarget->VirtualTextureStreaming;
	bool bDirty = Texture->MarkPackageDirty();
	Texture->PostEditChange();
	Texture->UpdateResource();
	
	const FString PackageFileName = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SavePackageArgs;
	SavePackageArgs.TopLevelFlags = RF_Public | RF_Standalone;

	const bool bSave = UPackage::SavePackage(Package, Texture, *PackageFileName, SavePackageArgs);

	return Texture;
#else
	return nullptr;
#endif
}

#undef LOCTEXT_NAMESPACE

