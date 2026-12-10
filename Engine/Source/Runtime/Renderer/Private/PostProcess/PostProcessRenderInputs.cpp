// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcess/PostProcessRenderInputs.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "Algo/StableSort.h"
#include "BufferVisualizationData.h"
#include "Curves/CurveFloat.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "FinalPostProcessSettings.h"
#include "Materials/IMaterial.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialRenderProxyDependencies.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "Textures/DefaultTextures.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::PostProcessRenderInputs::Private
{
	static const FTexture* GetTextureResource(const UTexture* Texture)
	{
		return Texture ? Texture->GetResource() : nullptr;
	}

	static void CaptureCurve(const UCurveFloat* Curve, TOptional<FRichCurve>& OutCurve)
	{
		if (Curve)
		{
			OutCurve.Emplace(Curve->FloatCurve);
		}
	}

	static bool IsPreviewBlendable(const UMaterialInterface& MaterialInterface, const UObject* PreviewBlendable)
	{
		if (!PreviewBlendable)
		{
			return false;
		}

		if (MaterialInterface.GetMaterial() == PreviewBlendable)
		{
			return true;
		}

		FMaterialInheritanceChain MaterialInheritance;
		MaterialInterface.GetMaterialInheritanceChain(MaterialInheritance);
		return MaterialInheritance.MaterialInstances.Contains(PreviewBlendable);
	}

	/**
	 * Material may be any IMaterial, including a runtime material that is not a UMaterialInterface. MaterialProxy is its
	 * GetRenderProxy(), so its own parameter values are drawn; the blendable location, blend mode and other asset
	 * properties come from its GetSourceAsset(). Captures nothing while GetSourceAsset() is null.
	 */
	static FPostProcessMaterialRenderInput CaptureMaterial(const IMaterial* Material, const UObject* PreviewBlendable = nullptr)
	{
		FPostProcessMaterialRenderInput Input;

		const UMaterialInterface* MaterialInterface = Material ? Material->GetSourceAsset() : nullptr;
		if (!MaterialInterface)
		{
			return Input;
		}

		{
			// Captured with no dependent to refresh it: a proxy-less material instance materializes instead of handing out its parent's proxy.
			UE::MaterialInstance::FScopedRenderProxyDependent DependencyScope(UE::MaterialInstance::ForceMaterializeRenderProxies);
			Input.MaterialProxy = Material->GetRenderProxy();
		}
		Input.Name = Material->GetUObject()->GetFName();
		Input.Location = MaterialInterface->GetBlendableLocation(MaterialInterface->GetMaterial());
		Input.BlendMode = MaterialInterface->GetBlendMode();
		Input.bIsPostProcessMaterial = MaterialInterface->IsPostProcessMaterial();
		Input.bIsPreviewBlendable = IsPreviewBlendable(*MaterialInterface, PreviewBlendable);

		const UMaterialInterface* DisplayMaterial = MaterialInterface;
		while (DisplayMaterial->IsA<UMaterialInstanceDynamic>() && static_cast<const UMaterialInstanceDynamic*>(DisplayMaterial)->Parent)
		{
			DisplayMaterial = static_cast<const UMaterialInstanceDynamic*>(DisplayMaterial)->Parent;
		}
		Input.DisplayName = DisplayMaterial->GetName();

		return Input;
	}

	static void CaptureMaterials(const FFinalPostProcessSettings& Settings, FPostProcessRenderInputs& OutInputs)
	{
		TArray<const FPostProcessMaterialNode*, TInlineAllocator<10>> Nodes;

		FBlendableEntry* Iterator = nullptr;
		while (const FPostProcessMaterialNode* Node = Settings.BlendableManager.IterateBlendables<FPostProcessMaterialNode>(Iterator))
		{
			// A runtime material whose asset has not resolved has no domain or location yet; it is captured once it resolves.
			if (Node->IsValid() && Node->GetMaterial()->GetSourceAsset())
			{
				Nodes.Add(Node);
			}
		}

		::Algo::StableSort(Nodes, [](const FPostProcessMaterialNode* A, const FPostProcessMaterialNode* B)
		{
			return FPostProcessMaterialNode::FCompare()(*A, *B);
		});

#if WITH_EDITORONLY_DATA
		const UObject* PreviewBlendable = Settings.PreviewBlendable;
#else
		const UObject* PreviewBlendable = nullptr;
#endif

		OutInputs.Materials.Reserve(Nodes.Num());
		for (const FPostProcessMaterialNode* Node : Nodes)
		{
			FPostProcessMaterialRenderInput& Material = OutInputs.Materials.Add_GetRef(CaptureMaterial(Node->GetMaterial(), PreviewBlendable));
			Material.Location = Node->GetLocation();
		}
	}

	static void CaptureBufferVisualization(const FSceneView& View, FPostProcessRenderInputs& OutInputs)
	{
		const FFinalPostProcessSettings& Settings = View.FinalPostProcessSettings;

		if (View.Family->EngineShowFlags.As<FVisualizeShowFlags>().VisualizeBuffer && GetBufferVisualizationData().IsInitialized())
		{
			const UMaterialInterface* VisMaterial = GetBufferVisualizationData().GetMaterial(View.CurrentBufferVisualizationMode);
			const UMaterial* Material = VisMaterial ? VisMaterial->GetMaterial() : nullptr;

			if (Material && Material->IsPostProcessMaterial())
			{
				OutInputs.BufferVisualizationMaterial = CaptureMaterial(Material);
			}
		}

		OutInputs.BufferVisualizationOverviewMaterials.Reserve(Settings.BufferVisualizationOverviewMaterials.Num());
		for (const UMaterialInterface* MaterialInterface : Settings.BufferVisualizationOverviewMaterials)
		{
			FBufferVisualizationOverviewRenderInput& Entry = OutInputs.BufferVisualizationOverviewMaterials.AddDefaulted_GetRef();

			if (const UMaterial* BaseMaterial = MaterialInterface ? MaterialInterface->GetMaterial() : nullptr)
			{
				Entry.Material = CaptureMaterial(MaterialInterface);
				Entry.PassLocation = BaseMaterial->BlendableLocation;
			}
		}
	}

	static bool HasAmbientCubemapMipGenSettingsWarning(const FFinalPostProcessSettings& Settings)
	{
#if WITH_EDITORONLY_DATA
		for (const FFinalPostProcessSettings::FCubemapEntry& ContributingCubemap : Settings.ContributingCubemaps)
		{
			// Platform configuration isn't resolved here, so TMGS_FromTextureGroup doesn't warn.
			if (ContributingCubemap.AmbientCubemap &&
				ContributingCubemap.AmbientCubemap->GetMipGenSettings() != TMGS_FromTextureGroup &&
				ContributingCubemap.AmbientCubemap->GetMipGenSettings() != TMGS_Angular)
			{
				return true;
			}
		}
#endif
		return false;
	}
}

void CapturePostProcessRenderInputs(const FSceneView& View, FPostProcessRenderInputs& OutInputs)
{
	using namespace UE::PostProcessRenderInputs::Private;

	check(IsInGameThread());

	const FFinalPostProcessSettings& Settings = View.FinalPostProcessSettings;

	OutInputs.BloomDirtMask = GetTextureResource(Settings.BloomDirtMask);
	OutInputs.AutoExposureMeterMask = GetTextureResource(Settings.AutoExposureMeterMask);
	OutInputs.LensFlareBokehShape = GetTextureResource(Settings.LensFlareBokehShape);
	OutInputs.DefaultLensFlareBokehShape = GetTextureResource(UE::Textures::GetDefaultTexture<UTexture2D>(UE::Textures::EDefaultTexture::DefaultBokeh));
	OutInputs.VignetteTexture = GetTextureResource(Settings.VignetteTexture);

	OutInputs.AmbientCubemaps.Reserve(Settings.ContributingCubemaps.Num());
	for (const FFinalPostProcessSettings::FCubemapEntry& Entry : Settings.ContributingCubemaps)
	{
		OutInputs.AmbientCubemaps.Add(GetTextureResource(Entry.AmbientCubemap));
	}
	OutInputs.bAmbientCubemapMipGenSettingsWarning = HasAmbientCubemapMipGenSettingsWarning(Settings);

	CaptureColorGradingLUTs(Settings, OutInputs);

	CaptureCurve(Settings.AutoExposureBiasCurve, OutInputs.AutoExposureBiasCurve);
	CaptureCurve(Settings.LocalExposureHighlightContrastCurve, OutInputs.LocalExposureHighlightContrastCurve);
	CaptureCurve(Settings.LocalExposureShadowContrastCurve, OutInputs.LocalExposureShadowContrastCurve);

	CaptureMaterials(Settings, OutInputs);
	CaptureBufferVisualization(View, OutInputs);

	OutInputs.VisualizeCalibrationColorMaterial = CaptureMaterial(Settings.VisualizeCalibrationColorMaterial);
	OutInputs.VisualizeCalibrationGrayscaleMaterial = CaptureMaterial(Settings.VisualizeCalibrationGrayscaleMaterial);
	OutInputs.VisualizeCalibrationCustomMaterial = CaptureMaterial(Settings.VisualizeCalibrationCustomMaterial);
	OutInputs.HighResScreenshotMaterial = CaptureMaterial(Settings.HighResScreenshotMaterial);
	OutInputs.HighResScreenshotMaskMaterial = CaptureMaterial(Settings.HighResScreenshotMaskMaterial);
	OutInputs.HighResScreenshotCaptureRegionMaterial = CaptureMaterial(Settings.HighResScreenshotCaptureRegionMaterial);
}
