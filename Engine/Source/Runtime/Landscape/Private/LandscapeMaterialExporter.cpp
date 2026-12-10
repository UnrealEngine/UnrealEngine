// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LandscapeMaterialExporter.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"

#if WITH_EDITOR

#include "CanvasTypes.h"
#include "EngineModule.h"
#include "LandscapeComponent.h"
#include "LandscapeProxy.h"
#include "LegacyScreenPercentageDriver.h"
#include "MaterialUtilities.h"
#include "PrimitiveSceneProxy.h"
#include "RendererInterface.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "SceneViewStateReference.h"
#include "TextureResource.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"

DEFINE_LOG_CATEGORY_STATIC(LogLandscapeMaterialExporter, Log, All);

static TAutoConsoleVariable<int32> CVarMaterialUtilitiesWarmupFrames(
	TEXT("MaterialUtilities.WarmupFrames"),
	10,
	TEXT("Number of frames to render before each capture in order to warmup various rendering systems (VT/Nanite/etc)."));

namespace
{
	/**
	 * Renders the scene a number of times equal to the value specified in CVarMaterialUtilitiesWarmupFrames.
	 * This is needed to ensure various rendering systems are primed properly before capturing.
	 */
	void PerformSceneRender(FCanvas& Canvas, FSceneViewFamily& ViewFamily, FSceneView& View, bool bWithWarmup)
	{
		if (bWithWarmup)
		{
			for (int32 i = 0; i < CVarMaterialUtilitiesWarmupFrames.GetValueOnGameThread(); i++)
			{
				// Increment frame index when warming up virtual textures.
				// This is necessary to jitter the virtual texture feedback location.
				View.OverrideFrameIndexValue = i;

				GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
			}
		}

		// Do final capture with deterministic frame index 0.
		View.OverrideFrameIndexValue = 0;

		GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
	}

	void RenderSceneToTexture(
		FSceneInterface* Scene,
		const FName& VisualizationMode,
		const FVector& ViewOrigin,
		const FMatrix& ViewRotationMatrix,
		const FMatrix& ProjectionMatrix,
		const TSet<FPrimitiveComponentId>& ShowOnlyPrimitives,
		const TSet<FPrimitiveComponentId>& HiddenPrimitives,
		FIntPoint TargetSize,
		float TargetGamma,
		bool bPerformWarmpup,
		TArray<FColor>& OutSamples)
	{
		auto RenderTargetTexture = NewObject<UTextureRenderTarget2D>();
		check(RenderTargetTexture);
		RenderTargetTexture->AddToRoot();
		RenderTargetTexture->ClearColor = FLinearColor::Transparent;
		RenderTargetTexture->TargetGamma = TargetGamma;
		RenderTargetTexture->InitCustomFormat(TargetSize.X, TargetSize.Y, PF_FloatRGBA, false);
		FTextureRenderTargetResource* RenderTargetResource = RenderTargetTexture->GameThread_GetRenderTargetResource();

		FSceneViewFamilyContext ViewFamily(
			FSceneViewFamily::ConstructionValues(RenderTargetResource, Scene, FEngineShowFlags(ESFIM_Game))
				.SetTime(FGameTime::GetTimeSinceAppStart())
			);

		// To enable visualization mode
		ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetPostProcessing(true);
		ViewFamily.EngineShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeBuffer(true);
		ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTonemapper(false);
		ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetScreenPercentage(false);
		ViewFamily.EngineShowFlags.AsMutable<FLightingShowFlags>().SetMegaLights(false);

		FSceneViewStateReference ViewState;

		FSceneViewInitOptions ViewInitOptions;
		ViewInitOptions.SetViewRectangle(FIntRect(0, 0, TargetSize.X, TargetSize.Y));
		ViewInitOptions.ViewFamily = &ViewFamily;
		ViewInitOptions.ViewOrigin = ViewOrigin;
		ViewInitOptions.ViewRotationMatrix = ViewRotationMatrix;
		ViewInitOptions.ProjectionMatrix = ProjectionMatrix;
		ViewInitOptions.SceneViewStateInterface = ViewState.GetForWorld(Scene->GetWorld());

		// If no "show only" primitives are provided, we must pass an unset TOptional - otherwise an empty set will mean no primitive should be visible.
		ViewInitOptions.ShowOnlyPrimitives = !ShowOnlyPrimitives.IsEmpty() ? TOptional<TSet<FPrimitiveComponentId>>(ShowOnlyPrimitives) : TOptional<TSet<FPrimitiveComponentId>>();
		ViewInitOptions.HiddenPrimitives = HiddenPrimitives;

		FSceneView* NewView = new FSceneView(ViewInitOptions);
		NewView->CurrentBufferVisualizationMode = VisualizationMode;
		ViewFamily.Views.Add(NewView);

		ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(
			ViewFamily, /* GlobalResolutionFraction = */ 1.0f));

		FCanvas Canvas(RenderTargetResource, NULL, FGameTime::GetTimeSinceAppStart(), Scene->GetShaderPlatform());
		Canvas.Clear(FLinearColor::Transparent);

		ViewFamily.ViewExtensions = GEngine->ViewExtensions->GatherActiveExtensions(FSceneViewExtensionContext(Scene));
		for (const FSceneViewExtensionRef& Extension : ViewFamily.ViewExtensions)
		{
			Extension->SetupViewFamily(ViewFamily);
			Extension->SetupView(ViewFamily, *NewView);
		}

		PerformSceneRender(Canvas, ViewFamily, *NewView, bPerformWarmpup);

		// Copy the contents of the remote texture to system memory
		OutSamples.SetNumUninitialized(TargetSize.X*TargetSize.Y);
		FReadSurfaceDataFlags ReadSurfaceDataFlags;
		ReadSurfaceDataFlags.SetLinearToGamma(false);
		RenderTargetResource->ReadPixelsPtr(OutSamples.GetData(), ReadSurfaceDataFlags, FIntRect(0, 0, TargetSize.X, TargetSize.Y));

		RenderTargetTexture->RemoveFromRoot();
		RenderTargetTexture = nullptr;
	}

	void RenderSceneToTextures(
		FSceneInterface* Scene,
		const FVector& ViewOrigin,
		const FMatrix& ViewRotationMatrix,
		const FMatrix& ProjectionMatrix,
		const TSet<FPrimitiveComponentId>& ShowOnlyPrimitives,
		const TSet<FPrimitiveComponentId>& HiddenPrimitives,
		FFlattenMaterial& OutFlattenMaterial)
	{
		TMap<EFlattenMaterialProperties, TPair<FName, float>>	SupportedProperties; // Property -> VisualisationMode|Gamma
		SupportedProperties.Add(EFlattenMaterialProperties::Diffuse) = TPair<FName, float>(FName("BaseColor"), true);	// BaseColor to gamma space
		SupportedProperties.Add(EFlattenMaterialProperties::Normal) = TPair<FName, float>(FName("WorldNormal"), false);	// Dump normal texture in linear space
		SupportedProperties.Add(EFlattenMaterialProperties::Metallic) = TPair<FName, float>(FName("Metallic"), false);	// Dump metallic texture in linear space
		SupportedProperties.Add(EFlattenMaterialProperties::Roughness) = TPair<FName, float>(FName("Roughness"), true);	// Roughness material powers color by 2.2, transform it back to linear
		SupportedProperties.Add(EFlattenMaterialProperties::Specular) = TPair<FName, float>(FName("Specular"), false);	// Dump specular texture in linear space

		bool bPerformWarmpup = true;
		for (int32 PropertyIndex = 0; PropertyIndex < (int32)EFlattenMaterialProperties::NumFlattenMaterialProperties; ++PropertyIndex)
		{
			const EFlattenMaterialProperties Property = (EFlattenMaterialProperties)PropertyIndex;
			if (OutFlattenMaterial.ShouldGenerateDataForProperty(Property))
			{
				TPair<FName, float>* PropertyInfo = SupportedProperties.Find(Property);
				if (PropertyInfo)
				{
					TArray<FColor>& Samples = OutFlattenMaterial.GetPropertySamples(Property);
					const FIntPoint& Size = OutFlattenMaterial.GetPropertySize(Property);
					const FName VisModeName = PropertyInfo->Key;
					const float Gamma = PropertyInfo->Value ? 2.2f : 1.0f;

					RenderSceneToTexture(Scene, VisModeName, ViewOrigin, ViewRotationMatrix, ProjectionMatrix, ShowOnlyPrimitives, HiddenPrimitives, Size, Gamma, bPerformWarmpup, Samples);
					bPerformWarmpup = false; // Perform warmup only on first render
				}
				else
				{
					UE_LOGF(LogLandscapeMaterialExporter, Error, "RenderSceneToTextures - Ignoring unsupported property");
				}
			}
		}
	}

	bool ExportLandscapeMaterial_Internal(const ALandscapeProxy* InLandscape, const TSet<FPrimitiveComponentId>& ShowOnlyPrimitives, const TSet<FPrimitiveComponentId>& HiddenPrimitives, FFlattenMaterial& OutFlattenMaterial)
	{
		check(InLandscape);

		FIntRect LandscapeRect = InLandscape->GetBoundingRect();
		FVector MidPoint = FVector(LandscapeRect.Min, 0.f) + FVector(LandscapeRect.Size(), 0.f)*0.5f;

		FVector LandscapeCenter = InLandscape->GetTransform().TransformPosition(MidPoint);
		FVector LandscapeExtent = FVector(LandscapeRect.Size(), 0.f)*InLandscape->GetActorScale()*0.5f;

		FVector ViewOrigin = LandscapeCenter;
		FMatrix ViewRotationMatrix = FInverseRotationMatrix(InLandscape->GetActorRotation());
		ViewRotationMatrix*= FMatrix(FPlane(1,	0,	0,	0),
								FPlane(0,	-1,	0,	0),
								FPlane(0,	0,	-1,	0),
								FPlane(0,	0,	0,	1));

		const FMatrix::FReal ZOffset = UE_OLD_WORLD_MAX;
		FMatrix ProjectionMatrix =  FReversedZOrthoMatrix(
			LandscapeExtent.X,
			LandscapeExtent.Y,
			0.5f / ZOffset,
			ZOffset);

		FSceneInterface* Scene = InLandscape->GetWorld()->Scene;

		RenderSceneToTextures(Scene, ViewOrigin, ViewRotationMatrix, ProjectionMatrix, ShowOnlyPrimitives, HiddenPrimitives, OutFlattenMaterial);

		OutFlattenMaterial.MaterialId = InLandscape->GetLandscapeGuid();
		return true;
	}
}

bool FLandscapeMaterialExporter::ExportLandscapeMaterial(const ALandscapeProxy* InLandscape, FFlattenMaterial& OutFlattenMaterial)
{
	bool bExportSuccess = false;

	if (InLandscape)
	{
		TSet<FPrimitiveComponentId> ShowOnlyPrimitives;

		// Include all landscape components scene proxies
		for (ULandscapeComponent* LandscapeComponent : InLandscape->LandscapeComponents)
		{
			if (LandscapeComponent && LandscapeComponent->SceneProxy)
			{
				ShowOnlyPrimitives.Add(LandscapeComponent->SceneProxy->GetPrimitiveComponentId());
			}
		}

		// Include Nanite landscape scene proxy - these are the ones that are actually visible when rendering LS with Nanite support
		if (InLandscape->HasNaniteComponents())
		{
			ShowOnlyPrimitives.Append(InLandscape->GetNanitePrimitiveComponentIds());
		}

		bExportSuccess = ExportLandscapeMaterial_Internal(InLandscape, ShowOnlyPrimitives, {}, OutFlattenMaterial);
	}

	if (!bExportSuccess)
	{
		UE_LOGF(LogLandscapeMaterialExporter, Warning, "ExportLandscapeMaterial: Failed to export material for the provided ALandcapeProxy (%ls)", InLandscape ? *InLandscape->GetName() : TEXT("<null>"));
	}

	return bExportSuccess;
}

bool FLandscapeMaterialExporter::ExportLandscapeMaterial(const ALandscapeProxy* InLandscape, const TSet<FPrimitiveComponentId>& HiddenPrimitives, FFlattenMaterial& OutFlattenMaterial)
{
	return ExportLandscapeMaterial_Internal(InLandscape, {}, HiddenPrimitives, OutFlattenMaterial);
}

bool FLandscapeMaterialExporter::ExportBaseColor(ULandscapeComponent* LandscapeComponent, int32 TextureSize, TArray<FColor>& OutSamples)
{
	ALandscapeProxy* LandscapeProxy = LandscapeComponent->GetLandscapeProxy();

	FIntPoint ComponentOrigin = LandscapeComponent->GetSectionBase() - LandscapeProxy->GetSectionBase();
	FIntPoint ComponentSize(LandscapeComponent->ComponentSizeQuads, LandscapeComponent->ComponentSizeQuads);
	FVector MidPoint = FVector(ComponentOrigin, 0.f) + FVector(ComponentSize, 0.f)*0.5f;

	FVector LandscapeCenter = LandscapeProxy->GetTransform().TransformPosition(MidPoint);
	FVector LandscapeExtent = FVector(ComponentSize, 0.f)*LandscapeProxy->GetActorScale()*0.5f;

	FVector ViewOrigin = LandscapeCenter;
	FMatrix ViewRotationMatrix = FInverseRotationMatrix(LandscapeProxy->GetActorRotation());
	ViewRotationMatrix *= FMatrix(FPlane(1, 0, 0, 0),
		FPlane(0, -1, 0, 0),
		FPlane(0, 0, -1, 0),
		FPlane(0, 0, 0, 1));

	const FMatrix::FReal ZOffset = UE_OLD_WORLD_MAX;
	FMatrix ProjectionMatrix = FReversedZOrthoMatrix(
		LandscapeExtent.X,
		LandscapeExtent.Y,
		0.5f / ZOffset,
		ZOffset);

	if (!LandscapeComponent->SceneProxy)
	{
		return false;
	}

	FSceneInterface* Scene = LandscapeProxy->GetWorld()->Scene;

	// Hide all but the component
	TSet<FPrimitiveComponentId> ShowOnlyPrimitives = { LandscapeComponent->SceneProxy->GetPrimitiveComponentId() };
	TSet<FPrimitiveComponentId> HiddenPrimitives;

	FIntPoint TargetSize(TextureSize, TextureSize);

	// Render diffuse texture using BufferVisualizationMode=BaseColor
	static const FName BaseColorName("BaseColor");
	const float BaseColorGamma = 2.2f;
	RenderSceneToTexture(Scene, BaseColorName, ViewOrigin, ViewRotationMatrix, ProjectionMatrix, ShowOnlyPrimitives, HiddenPrimitives, TargetSize, BaseColorGamma, true, OutSamples);
	return true;
}

#endif // WITH_EDITOR
