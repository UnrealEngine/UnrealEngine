// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintVisualize.h"

#include "Engine/Engine.h"
#include "Engine/Texture.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "SceneManagement.h"
#include "TextureResource.h"

PRAGMA_DISABLE_DEPRECATION_WARNINGS
EVertexColorViewMode::Type GVertexColorViewMode = EVertexColorViewMode::Color;
TWeakObjectPtr<UTexture> GVertexViewModeOverrideTexture;
float GVertexViewModeOverrideUVChannel = 0.0f;
FString GVertexViewModeOverrideOwnerName;
bool ShouldProxyUseVertexColorVisualization(FName OwnerName) { return false; }
PRAGMA_ENABLE_DEPRECATION_WARNINGS

namespace MeshPaintVisualize
{ 
	static EMeshPaintVisualizePaintMode::Type GPaintMode = EMeshPaintVisualizePaintMode::VertexColor;
	static EMeshPaintVisualizeShowMode::Type GShowMode = EMeshPaintVisualizeShowMode::ShowAll;
	static EVertexColorViewMode::Type GChannelMode = EVertexColorViewMode::Color;
	
	static TWeakObjectPtr<UTexture> GTextureAsset = nullptr;
	static FRHITexture* GTextureRHI_GameThread = nullptr;
	static FRHITexture* GTextureRHI_RenderThread = nullptr;
	static int32 GTextureCoordinateIndex = 0;
	static FVector4f GWorldChannelScaleBias(1.0f, 1.0f, 0.0f, 0.0f);
	static FVector4f GWorldChannelClamp(0.0f, 0.0f, 1.0f, 1.0f);
	static FVector4f GWorldChannelScaleBias_RenderThread(1.0f, 1.0f, 0.0f, 0.0f);
	static FVector4f GWorldChannelClamp_RenderThread(0.0f, 0.0f, 1.0f, 1.0f);

	/** Shows the texture of a world channel: the parent material projects it from world XY with the two vectors. */
	class FWorldChannelMaterialRenderProxy final : public FColoredTexturedMaterialRenderProxy
	{
	public:
		FWorldChannelMaterialRenderProxy(const FMaterialRenderProxy* InParent, FLinearColor const& InChannelMask, const UTexture* InTexture, FVector4f const& InScaleBias, FVector4f const& InClamp)
			: FColoredTexturedMaterialRenderProxy(InParent, InChannelMask, FName(TEXT("ChannelMask")), InTexture, FName(TEXT("PaintTexture")))
			, ScaleBias(InScaleBias.X, InScaleBias.Y, InScaleBias.Z, InScaleBias.W)
			, Clamp(InClamp.X, InClamp.Y, InClamp.Z, InClamp.W)
		{
		}

		virtual bool GetParameterValue(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, FMaterialParameterValue& OutValue, const FMaterialRenderContext& Context) const override
		{
			static const FName ScaleBiasName(TEXT("WorldChannelScaleBias"));
			static const FName ClampName(TEXT("WorldChannelClamp"));
			if (Type == EMaterialParameterType::Vector && ParameterInfo.Name == ScaleBiasName)
			{
				OutValue = ScaleBias;
				return true;
			}
			if (Type == EMaterialParameterType::Vector && ParameterInfo.Name == ClampName)
			{
				OutValue = Clamp;
				return true;
			}
			return FColoredTexturedMaterialRenderProxy::GetParameterValue(Type, ParameterInfo, OutValue, Context);
		}

	private:
		FLinearColor ScaleBias;
		FLinearColor Clamp;
	};

	void SetPaintMode(EMeshPaintVisualizePaintMode::Type PaintMode)
	{
		GPaintMode = PaintMode;
	}

	EMeshPaintVisualizePaintMode::Type GetPaintMode()
	{
		return GPaintMode;
	}

	bool ShouldVisualizeUnselected()
	{
		return GPaintMode == EMeshPaintVisualizePaintMode::WorldChannel && GTextureAsset.IsValid();
	}

	void SetShowMode(EMeshPaintVisualizeShowMode::Type ShowMode)
	{
		GShowMode = ShowMode;
	}

	EMeshPaintVisualizeShowMode::Type GetShowMode()
	{
		return GShowMode;
	}

	void SetChannelMode(EVertexColorViewMode::Type ChannelMode)
	{
		GChannelMode = ChannelMode;
	}

	EVertexColorViewMode::Type GetChannelMode()
	{
		return GChannelMode;
	}

	void SetTextureAsset(TWeakObjectPtr<UTexture> Texture)
	{
		GTextureAsset = Texture;
		
		UTexture* TexturePtr = Texture.Get();
		FTextureResource* TextureResource = TexturePtr != nullptr ? TexturePtr->GetResource() : nullptr;
		FRHITexture* TextureRHI = TextureResource != nullptr ? TextureResource->GetTexture2DRHI() : nullptr;
		if (TextureRHI != GTextureRHI_GameThread)
		{
			GTextureRHI_GameThread = TextureRHI;
			ENQUEUE_RENDER_COMMAND(SetMeshPaintVisualizeTexture)([TextureRHI](FRHICommandListImmediate& RHICmdList)
			{
				GTextureRHI_RenderThread = TextureRHI;
			});
		}
	}

	FRHITexture* GetTextureAsset_RenderThread()
	{
		return GTextureRHI_RenderThread;
	}

	void SetTextureCoordinateIndex(int32 Index)
	{
		GTextureCoordinateIndex = Index;
	}

	int32 GetTextureCoordinateIndex()
	{
		return GTextureCoordinateIndex;
	}

	void SetWorldChannelProjection(FVector4f const& InScaleBias, FVector4f const& InClamp)
	{
		if (InScaleBias == GWorldChannelScaleBias && InClamp == GWorldChannelClamp)
		{
			return;
		}
		GWorldChannelScaleBias = InScaleBias;
		GWorldChannelClamp = InClamp;
		ENQUEUE_RENDER_COMMAND(SetMeshPaintVisualizeWorldChannel)([InScaleBias, InClamp](FRHICommandListImmediate& RHICmdList)
		{
			GWorldChannelScaleBias_RenderThread = InScaleBias;
			GWorldChannelClamp_RenderThread = InClamp;
		});
	}

	void GetWorldChannelProjection(FVector4f& OutScaleBias, FVector4f& OutClamp)
	{
		OutScaleBias = GWorldChannelScaleBias;
		OutClamp = GWorldChannelClamp;
	}

	void GetWorldChannelProjection_RenderThread(FVector4f& OutScaleBias, FVector4f& OutClamp)
	{
		OutScaleBias = GWorldChannelScaleBias_RenderThread;
		OutClamp = GWorldChannelClamp_RenderThread;
	}

	/** The channels the texture views show, as a mask the materials multiply the texture by. */
	static FLinearColor GetChannelMaskColor()
	{
		switch (GChannelMode)
		{
		case EVertexColorViewMode::Alpha:
			return FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);
		case EVertexColorViewMode::Red:
			return FLinearColor(1.0f, 0.0f, 0.0f, 0.0f);
		case EVertexColorViewMode::Green:
			return FLinearColor(0.0f, 1.0f, 0.0f, 0.0f);
		case EVertexColorViewMode::Blue:
			return FLinearColor(0.0f, 0.0f, 1.0f, 0.0f);
		default:
			return FLinearColor(1.0f, 1.0f, 1.0f, 0.0f);
		}
	}

	FMaterialRenderProxy* GetWorldChannelMaterialRenderProxy(UMaterialInterface const* InMaterial)
	{
#if WITH_EDITORONLY_DATA
		// InMaterial projects the texture parameter PaintTexture with the vector parameters WorldChannelScaleBias, WorldChannelClamp and ChannelMask.
		if (GPaintMode == EMeshPaintVisualizePaintMode::WorldChannel && GTextureAsset.IsValid() && InMaterial != nullptr)
		{
			return new FWorldChannelMaterialRenderProxy(InMaterial->GetRenderProxy(), GetChannelMaskColor(), GTextureAsset.Get(),
				GWorldChannelScaleBias_RenderThread, GWorldChannelClamp_RenderThread);
		}
#endif
		return nullptr;
	}

	FMaterialRenderProxy* GetMaterialRenderProxy(bool bIsSelected, bool bIsHovered)
	{
		UMaterial* VertexColorVisualizationMaterial = nullptr;
		const FLinearColor MaterialColor = GetChannelMaskColor();

		switch (GChannelMode)
		{
		case EVertexColorViewMode::Color:
			VertexColorVisualizationMaterial = GEngine->VertexColorViewModeMaterial_ColorOnly;
			break;
		case EVertexColorViewMode::Alpha:
			VertexColorVisualizationMaterial = GEngine->VertexColorViewModeMaterial_AlphaAsColor;
			break;
		case EVertexColorViewMode::Red:
			VertexColorVisualizationMaterial = GEngine->VertexColorViewModeMaterial_RedOnly;
			break;
		case EVertexColorViewMode::Green:
			VertexColorVisualizationMaterial = GEngine->VertexColorViewModeMaterial_GreenOnly;
			break;
		case EVertexColorViewMode::Blue:
			VertexColorVisualizationMaterial = GEngine->VertexColorViewModeMaterial_BlueOnly;
			break;
		}

		if (GPaintMode == EMeshPaintVisualizePaintMode::VertexColor && VertexColorVisualizationMaterial != nullptr)
		{
			return new FColoredMaterialRenderProxy(
				VertexColorVisualizationMaterial->GetRenderProxy(),
				GetSelectionColor(FLinearColor::White, bIsSelected, bIsHovered));
		}

		if (GPaintMode == EMeshPaintVisualizePaintMode::TextureColor)
		{
 			return new FColoredMaterialRenderProxy(
 				GEngine->TextureColorViewModeMaterial->GetRenderProxy(),
 				MaterialColor);
		}

#if WITH_EDITORONLY_DATA
		if (GPaintMode == EMeshPaintVisualizePaintMode::TextureAsset && GTextureAsset.IsValid() && GEngine->TexturePaintingMaskMaterial)
		{
			FColoredTexturedMaterialRenderProxy* TextureColorVisualizationMaterialInstance = new FColoredTexturedMaterialRenderProxy(
				GEngine->TexturePaintingMaskMaterial->GetRenderProxy(),
				MaterialColor,
				NAME_Color,
				GTextureAsset.Get(),
				NAME_LinearColor);

			TextureColorVisualizationMaterialInstance->UVChannel = (float)GTextureCoordinateIndex;
			TextureColorVisualizationMaterialInstance->UVChannelParamName = FName("UVChannel");

			return TextureColorVisualizationMaterialInstance;
		}

		if (GPaintMode == EMeshPaintVisualizePaintMode::WorldChannel)
		{
			return GetWorldChannelMaterialRenderProxy(GEngine->MeshPaintWorldChannelMaterial.Get());
		}
#endif

		return nullptr;
	}
}
