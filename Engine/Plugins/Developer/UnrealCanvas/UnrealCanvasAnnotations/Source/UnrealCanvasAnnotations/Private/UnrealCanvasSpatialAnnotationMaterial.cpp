// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationMaterial.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInterface.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/Package.h"
#include "SceneTypes.h"
#include "MaterialDomain.h"
#include "Engine/EngineTypes.h"

#if WITH_EDITOR
#include "MaterialEditingLibrary.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogUnrealCanvasAnnotationMaterial, Display, All);

namespace UnrealCanvasSpatialAnnotation
{
	namespace
	{
		static TStrongObjectPtr<UMaterialInterface> GCachedBaseMaterial;

		UMaterialInterface* LoadFallback()
		{
			return LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		}

#if WITH_EDITOR
		UMaterialInterface* BuildProgrammaticMaterial()
		{
			UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
			if (!Material)
			{
				return nullptr;
			}

			Material->MaterialDomain = MD_Surface;
			Material->BlendMode      = BLEND_Translucent;
			Material->SetShadingModel(MSM_DefaultLit);
			Material->TranslucencyLightingMode = TLM_SurfacePerPixelLighting;

			UMaterialExpressionVectorParameter* ColorParam =
				Cast<UMaterialExpressionVectorParameter>(UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionVectorParameter::StaticClass(), -400, -100));
			UMaterialExpressionScalarParameter* OpacityParam =
				Cast<UMaterialExpressionScalarParameter>(UMaterialEditingLibrary::CreateMaterialExpression(
					Material, UMaterialExpressionScalarParameter::StaticClass(), -400, 120));
			if (!ColorParam || !OpacityParam)
			{
				return nullptr;
			}

			ColorParam->ParameterName = TEXT("Color");
			ColorParam->DefaultValue  = FLinearColor(0.2f, 0.5f, 0.9f, 1.0f);

			OpacityParam->ParameterName = TEXT("Opacity");
			OpacityParam->DefaultValue  = 0.4f;

			UMaterialEditingLibrary::ConnectMaterialProperty(ColorParam,   FString(), MP_BaseColor);
			UMaterialEditingLibrary::ConnectMaterialProperty(OpacityParam, FString(), MP_Opacity);

			Material->PreEditChange(nullptr);
			Material->PostEditChange();
			return Material;
		}
#endif
	}

	UMaterialInterface* GetProxyBaseMaterial()
	{
		if (GCachedBaseMaterial.IsValid())
		{
			return GCachedBaseMaterial.Get();
		}

		UMaterialInterface* Result = nullptr;
#if WITH_EDITOR
		Result = BuildProgrammaticMaterial();
#endif
		if (!Result)
		{
			Result = LoadFallback();
			UE_LOGF(LogUnrealCanvasAnnotationMaterial, Warning,
				"[UnrealCanvasSpatialAnnotation] Programmatic annotation material unavailable; using BasicShapeMaterial fallback (cube renders opaque/untinted).");
		}

		GCachedBaseMaterial.Reset(Result);
		return Result;
	}
}
