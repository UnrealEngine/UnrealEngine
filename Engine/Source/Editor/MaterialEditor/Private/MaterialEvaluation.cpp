// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEvaluation.h"
#include "ShowFlags/LightingShowFlags.h"
#include "ShowFlags/PostProcessShowFlags.h"

#include "AssetCompilingManager.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Set.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineModule.h"
#include "GameTime.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapper.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LegacyScreenPercentageDriver.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxyDependencies.h"
#include "Misc/Paths.h"
#include "RendererInterface.h"
#include "RHICommandList.h"
#include "RHITypes.h"
#include "RenderingThread.h"
#include "RenderUtils.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShowFlags.h"
#include "Streaming/StreamableRenderResourceState.h"
#include "TextureCompiler.h"
#include "TextureResource.h"
#include "ThumbnailHelpers.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UnrealClient.h"
#include "UnrealEdGlobals.h"
#include "UObject/Package.h"

namespace UE::MaterialEditor::Evaluation
{
	namespace Private
	{
		// Pages for UVs the tile's own mip does not cover arrive through feedback, each draw loading what the previous one asked for.
		constexpr int32 VirtualTextureFeedbackDraws = 8;

		// As long as the material baking module waits.
		constexpr float StreamingTimeLimitSeconds = 30.0f;

		// Matches UStreamableRenderAsset::WaitForPendingInitOrStreaming.
		constexpr float StreamingSleepSeconds = 0.010f;

		bool StreamTextureList(TArray<UTexture*> Textures, FString& OutError)
		{
			Textures.Remove(nullptr);

			FTextureCompilingManager::Get().FinishCompilation(Textures);
			TArray<UTexture*> Streaming;
			for (UTexture* Texture : Textures)
			{
				if (Texture->IsStreamable())
				{
					// Forcing residency again would replace a longer residency another caller asked for.
					if (!Texture->ShouldMipLevelsBeForcedResident())
					{
						Texture->SetForceMipLevelsToBeResident(StreamingTimeLimitSeconds, 0xFFFFFFFF);
					}
					Texture->StreamIn(FStreamableRenderResourceState::MAX_LOD_COUNT, true);
					Streaming.Add(Texture);
				}
			}

			// Waits for these textures only: the streaming manager's global wait also waits for, and times out on, whatever
			// else the editor is streaming.
			const double DeadlineSeconds = FPlatformTime::Seconds() + StreamingTimeLimitSeconds;
			while (true)
			{
				Streaming.RemoveAll([](UTexture* Texture)
				{
					Texture->TickStreaming();
					if (Texture->HasPendingInitOrStreaming())
					{
						return false;
					}
					// StreamIn is refused while another stream of the texture is in flight, so ask again once that one is done.
					return Texture->IsFullyStreamedIn() || !Texture->StreamIn(FStreamableRenderResourceState::MAX_LOD_COUNT, true);
				});
				if (Streaming.IsEmpty())
				{
					return true;
				}
				if (FPlatformTime::Seconds() >= DeadlineSeconds)
				{
					OutError = FString::Printf(TEXT("%s and %d other texture(s) did not finish streaming in %.0f seconds"), *Streaming[0]->GetPathName(), Streaming.Num() - 1, StreamingTimeLimitSeconds);
					return false;
				}
				FAssetCompilingManager::Get().ProcessAsyncTasks(true);
				FTextureCompilingManager::Get().FinishCompilation(Streaming);
				FlushRenderingCommands();
				FPlatformProcess::Sleep(StreamingSleepSeconds);
			}
		}

		// Streams every mip of the textures the draw may sample, as the material baking module does before it draws. Any
		// node of the graph may be evaluated, so this is every texture the graph references, not only those the material's
		// outputs use. Returns false, with the reason in OutError, if they do not finish streaming in time.
		bool StreamTextures(UMaterialInterface* Material, const FMaterialParameterOverrides& Overrides, FString& OutError)
		{
			TArray<UTexture*> Textures;
			Material->GetUsedTextures(Textures);
			TSet<const UTexture*> ReferencedTextures;
			Material->GetReferencedTexturesAndOverrides(ReferencedTextures);
			for (const UTexture* Texture : ReferencedTextures)
			{
				// Only the streaming state changes, which a const query result does not forbid.
				Textures.AddUnique(const_cast<UTexture*>(Texture));
			}
			for (const TPair<FName, TObjectPtr<UTexture>>& Override : Overrides.Textures)
			{
				if (Override.Value)
				{
					Textures.AddUnique(Override.Value);
				}
			}
			return StreamTextureList(MoveTemp(Textures), OutError);
		}

		bool PrepareThumbnailScene(FMaterialThumbnailScene& Scene, FString& OutError)
		{
			UThumbnailManager& ThumbnailManager = UThumbnailManager::Get();
			TArray<UMaterialInterface*> Materials;
			if (ThumbnailManager.EditorSkySphere)
			{
				for (const FStaticMaterial& StaticMaterial : ThumbnailManager.EditorSkySphere->GetStaticMaterials())
				{
					Materials.AddUnique(StaticMaterial.MaterialInterface);
				}
			}
			Materials.AddUnique(ThumbnailManager.FloorPlaneMaterial);
			Materials.Remove(nullptr);

			TArray<UTexture*> Textures;
			Textures.Add(ThumbnailManager.AmbientCubemap);
			for (UMaterialInterface* SceneMaterial : Materials)
			{
				SceneMaterial->EnsureIsComplete();
				TArray<UTexture*> MaterialTextures;
				SceneMaterial->GetUsedTextures(MaterialTextures);
				for (UTexture* Texture : MaterialTextures)
				{
					Textures.AddUnique(Texture);
				}
			}
			if (!StreamTextureList(MoveTemp(Textures), OutError))
			{
				return false;
			}

			if (Scene.SkyLight)
			{
				Scene.SkyLight->SetCaptureIsDirty();
			}
			Scene.UpdateCaptureContents();
			FlushRenderingCommands();
			return true;
		}

		bool WriteFiles(TArray<FLinearColor>& Pixels, int32 Size, const FString& ExrPath, FString& OutError)
		{
			for (FLinearColor& Pixel : Pixels)
			{
				Pixel.A = 1.0f;
			}

			IFileManager::Get().MakeDirectory(*FPaths::GetPath(ExrPath), true);
			const FImageView Image(Pixels.GetData(), Size, Size);
			if (!FImageUtils::SaveImageByExtension(*ExrPath, Image, (int32)EImageCompressionQuality::Uncompressed))
			{
				OutError = FString::Printf(TEXT("could not write '%s'"), *ExrPath);
				return false;
			}

			FImage Png;
			Image.CopyTo(Png, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
			const FString PngPath = FPaths::ChangeExtension(ExrPath, TEXT("png"));
			if (!FImageUtils::SaveImageByExtension(*PngPath, Png))
			{
				OutError = FString::Printf(TEXT("could not write '%s'"), *PngPath);
				return false;
			}
			return true;
		}

		class FSphereMaterialThumbnailScene : public FMaterialThumbnailScene
		{
		public:
			void SetMaterialInterface(UMaterialInterface* Material)
			{
				FMaterialThumbnailScene::SetMaterialInterface(Material);
				if (!bForcePlaneThumbnail)
				{
					return;
				}

				UStaticMeshComponent* Component = PreviewActor->GetStaticMeshComponent();
				FTransform Transform = FTransform::Identity;
				Transform.SetScale3D(FVector(0.8f));
				Component->SetStaticMesh(GUnrealEd->GetThumbnailManager()->EditorSphere);
				Component->SetRelativeTransform(Transform);
				Component->UpdateBounds();
				Transform.SetLocation(-Component->Bounds.Origin + FVector(0, 0, GetBoundsZOffset(Component->Bounds)));
				Component->SetRelativeTransform(Transform);
				Component->RecreateRenderState_Concurrent();
				bForcePlaneThumbnail = false;
			}
		};
	}

	FMaterialEvaluationResource::FMaterialEvaluationResource(UMaterialInterface* InMaterial, UMaterialInterface* InShaderMapOwner, EMaterialQualityLevel::Type InQualityLevel, UMaterialExpression* InExpression, int32 InOutputIndex, const FMaterialParameterOverrides& InOverrides)
		: FMatExpressionPreview(InExpression, InOutputIndex)
		, Material(InMaterial)
		, ShaderMapOwner(InShaderMapOwner)
		, Overrides(InOverrides)
	{
		SetQualityLevelProperties(GMaxRHIShaderPlatform, InQualityLevel);

		// The node preview references the base material's textures, but an instance's static permutation (its material
		// layers) can sample textures the base material does not, so take the owner's list as FMaterialResource does.
		if (const UMaterialInstance* OwnerInstance = Cast<UMaterialInstance>(InShaderMapOwner))
		{
			const TArrayView<const TObjectPtr<UObject>> OwnerTextures = OwnerInstance->GetReferencedTextures();
			if (!OwnerTextures.IsEmpty())
			{
				ReferencedTextures.Reset();
				ReferencedTextures.Append(OwnerTextures.GetData(), OwnerTextures.Num());
			}
			const TConstArrayView<TObjectPtr<UTextureCollection>> OwnerTextureCollections = OwnerInstance->GetReferencedTextureCollections();
			if (!OwnerTextureCollections.IsEmpty())
			{
				ReferencedTextureCollections.Reset();
				ReferencedTextureCollections.Append(OwnerTextureCollections.GetData(), OwnerTextureCollections.Num());
			}
		}

		// An instance with no render proxy of its own hands out its parent's, which a reparent can release while this
		// resource still reads it. The instance's own proxy lives as long as the instance, which this resource keeps.
		UE::MaterialInstance::FScopedRenderProxyDependent ForceMaterialize(UE::MaterialInstance::ForceMaterializeRenderProxies);
		MaterialProxy = InMaterial->GetRenderProxy();
	}

	void FMaterialEvaluationResource::AddReferencedObjects(FReferenceCollector& Collector)
	{
		FMatExpressionPreview::AddReferencedObjects(Collector);
		Collector.AddReferencedObject(Material);
		Collector.AddReferencedObject(ShaderMapOwner);
		Collector.AddReferencedObjects(Overrides.Textures);
	}

	void FMaterialEvaluationResource::GetStaticParameterSet(FStaticParameterSet& OutSet) const
	{
		FMatExpressionPreview::GetStaticParameterSet(OutSet);
		if (ShaderMapOwner)
		{
			ShaderMapOwner->GetStaticParameterValues(OutSet);
		}
	}

	bool FMaterialEvaluationResource::GetParameterValue(EMaterialParameterType Type, const FHashedMaterialParameterInfo& ParameterInfo, FMaterialParameterValue& OutValue, const FMaterialRenderContext& Context) const
	{
		const FName Name = ScriptNameToName(ParameterInfo.Name);
		switch (Type)
		{
		case EMaterialParameterType::Scalar:
			if (const float* Value = Overrides.Scalars.Find(Name))
			{
				OutValue = *Value;
				return true;
			}
			break;
		case EMaterialParameterType::Vector:
			if (const FLinearColor* Value = Overrides.Vectors.Find(Name))
			{
				OutValue = *Value;
				return true;
			}
			break;
		case EMaterialParameterType::Texture:
			if (const TObjectPtr<UTexture>* Value = Overrides.Textures.Find(Name))
			{
				OutValue = Value->Get();
				return true;
			}
			break;
		default:
			break;
		}
		return MaterialProxy && MaterialProxy->GetParameterValue(Type, ParameterInfo, OutValue, Context);
	}

	UMaterialInterface* FMaterialEvaluationResource::GetMaterialInterface() const
	{
		return ShaderMapOwner;
	}

	bool FMaterialEvaluationResource::RenderToFiles(int32 Size, float Time, const FString& ExrPath, FString& OutError)
	{
		if (!Private::StreamTextures(Material, Overrides, OutError))
		{
			return false;
		}

		UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
		RenderTarget->ClearColor = FLinearColor::Black;
		RenderTarget->InitCustomFormat(Size, Size, PF_A32B32G32R32F, true);
		RenderTarget->UpdateResourceImmediate(true);
		FTextureRenderTargetResource* RenderTargetResource = RenderTarget->GameThread_GetRenderTargetResource();

		// The compile's shader map reaches the rendering thread with a render command.
		FlushRenderingCommands();

		auto Draw = [this, RenderTargetResource, Size, Time]()
		{
			FCanvas Canvas(RenderTargetResource, nullptr, FGameTime::CreateUndilated(Time, 0.0f), GMaxRHIShaderPlatform);
			Canvas.Clear(FLinearColor::Black);
			FCanvasTileItem Tile(FVector2D(0.0, 0.0), this, FVector2D(Size, Size), FVector2D(0.0, 0.0), FVector2D(1.0, 1.0));
			Canvas.DrawItem(Tile);
			Canvas.Flush_GameThread();
			FlushRenderingCommands();
		};

		Draw();

		const FMaterialShaderMap* ShaderMap = GetGameThreadShaderMap();
		if (ShaderMap && ShaderMap->GetEstimatedNumVirtualTextureLookups() > 0 && UseVirtualTexturing(GMaxRHIShaderPlatform))
		{
			// The first draw allocated the virtual textures; load every page the tile's mip needs before drawing again.
			const ERHIFeatureLevel::Type TileFeatureLevel = FMaterial::GetFeatureLevel();
			const FMaterialRenderProxy* Proxy = this;
			ENQUEUE_RENDER_COMMAND(LoadMaterialEvaluationVirtualTextureTiles)([Proxy, Size, TileFeatureLevel](FRHICommandListImmediate& RHICmdList)
			{
				GetRendererModule().RequestVirtualTextureTiles(Proxy, FVector2D(Size, Size), TileFeatureLevel);
				GetRendererModule().LoadPendingVirtualTextureTiles(RHICmdList, TileFeatureLevel);
			});
			FlushRenderingCommands();

			for (int32 FeedbackDraw = 0; FeedbackDraw < Private::VirtualTextureFeedbackDraws; ++FeedbackDraw)
			{
				Draw();
			}
		}

		TArray<FLinearColor> Pixels;
		FReadSurfaceDataFlags ReadFlags(RCM_MinMax);
		ReadFlags.SetLinearToGamma(false);
		const bool bRead = RenderTargetResource->ReadLinearColorPixels(Pixels, ReadFlags, FIntRect(0, 0, Size, Size));
		RenderTarget->ReleaseResource();
		RenderTarget->MarkAsGarbage();

		if (!bRead || Pixels.Num() != Size * Size)
		{
			OutError = FString::Printf(TEXT("could not read back the %d x %d evaluation"), Size, Size);
			return false;
		}
		return Private::WriteFiles(Pixels, Size, ExrPath, OutError);
	}

	FMaterialThumbnailEvaluation::FMaterialThumbnailEvaluation(UMaterialInterface* InMaterial, const FMaterialParameterOverrides& InOverrides)
		: Material(InMaterial)
		, Overrides(InOverrides)
	{
		UMaterialInterface* Base = InMaterial;
		UMaterial* BaseMaterial = InMaterial->GetMaterial();
		const bool bBaseCoversStaticMesh = BaseMaterial && BaseMaterial->bUsedAsSpecialEngineMaterial && BaseMaterial->GetUsageByFlag(MATUSAGE_StaticMesh);
		if (!bBaseCoversStaticMesh && !InMaterial->GetUsageByFlag(MATUSAGE_StaticMesh))
		{
			UsageInstance = NewObject<UMaterialInstanceConstant>(GetTransientPackage());
			UsageInstance->bIsStaticMeshUsagePreview = true;
			UsageInstance->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(InMaterial);
			UsageInstance->BasePropertyOverrides.bOverride_UsageFlags = 1 << MATUSAGE_StaticMesh;
			UsageInstance->BasePropertyOverrides.UsageFlags = 1 << MATUSAGE_StaticMesh;
			UsageInstance->UpdateStaticPermutation();
			Base = UsageInstance;
		}

		RenderMaterial = UMaterialInstanceDynamic::Create(Base, GetTransientPackage());
		for (const TPair<FName, float>& Scalar : Overrides.Scalars)
		{
			RenderMaterial->SetScalarParameterValue(Scalar.Key, Scalar.Value);
		}
		for (const TPair<FName, FLinearColor>& Vector : Overrides.Vectors)
		{
			RenderMaterial->SetVectorParameterValue(Vector.Key, Vector.Value);
		}
		for (const TPair<FName, TObjectPtr<UTexture>>& Texture : Overrides.Textures)
		{
			RenderMaterial->SetTextureParameterValue(Texture.Key, Texture.Value);
		}

		TUniquePtr<Private::FSphereMaterialThumbnailScene> SphereScene = MakeUnique<Private::FSphereMaterialThumbnailScene>();
		SphereScene->SetMaterialInterface(RenderMaterial);
		Scene = MoveTemp(SphereScene);
	}

	FMaterialThumbnailEvaluation::~FMaterialThumbnailEvaluation()
	{
		FlushRenderingCommands();
		Scene.Reset();
	}

	void FMaterialThumbnailEvaluation::AddReferencedObjects(FReferenceCollector& Collector)
	{
		Collector.AddReferencedObject(Material);
		Collector.AddReferencedObject(UsageInstance);
		Collector.AddReferencedObject(RenderMaterial);
		Collector.AddReferencedObjects(Overrides.Textures);
	}

	FString FMaterialThumbnailEvaluation::GetReferencerName() const
	{
		return TEXT("UE::MaterialEditor::Evaluation::FMaterialThumbnailEvaluation");
	}

	UMaterialInterface* FMaterialThumbnailEvaluation::GetMaterial() const
	{
		return Material;
	}

	UMaterialInstanceDynamic* FMaterialThumbnailEvaluation::GetRenderMaterial() const
	{
		return RenderMaterial;
	}

	bool FMaterialThumbnailEvaluation::RenderToFiles(int32 Size, float Time, const FString& ExrPath, FString& OutError)
	{
		if (!Private::StreamTextures(RenderMaterial, Overrides, OutError) || !Private::PrepareThumbnailScene(*Scene, OutError))
		{
			return false;
		}

		UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
		RenderTarget->ClearColor = FLinearColor::Black;
		RenderTarget->InitCustomFormat(Size, Size, PF_A32B32G32R32F, true);
		RenderTarget->UpdateResourceImmediate(true);
		FTextureRenderTargetResource* RenderTargetResource = RenderTarget->GameThread_GetRenderTargetResource();

		FlushRenderingCommands();

		{
			const FGameTime GameTime = FGameTime::CreateUndilated(Time, 0.0f);
			FCanvas Canvas(RenderTargetResource, nullptr, GameTime, GMaxRHIShaderPlatform);
			Canvas.Clear(FLinearColor::Black);

			FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(RenderTargetResource, Scene->GetScene(), FEngineShowFlags(ESFIM_Game)).SetTime(GameTime).SetRealtimeUpdate(false));
			ViewFamily.SceneCaptureSource = SCS_FinalColorHDR;
			ViewFamily.ExposureSettings.bFixed = true;
			ViewFamily.ExposureSettings.FixedEV100 = 0.0f;
			ViewFamily.EngineShowFlags.DisableAdvancedFeatures();
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetMotionBlur(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetAntiAliasing(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetTemporalAA(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetBloom(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetLensFlares(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetVignette(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetGrain(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetDepthOfField(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetColorGrading(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetToneCurve(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetScreenPercentage(false);
			ViewFamily.EngineShowFlags.AsMutable<FLightingShowFlags>().SetAmbientOcclusion(false);
			ViewFamily.EngineShowFlags.AsMutable<FLightingShowFlags>().SetDistanceFieldAO(false);
			ViewFamily.EngineShowFlags.AsMutable<FPostProcessShowFlags>().SetSeparateTranslucency(Scene->ShouldSetSeparateTranslucency(RenderMaterial));

			FSceneView* View = Scene->CreateView(&ViewFamily, 0, 0, Size, Size);
			check(View);
			ViewFamily.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(ViewFamily, 1.0f));
			ViewFamily.ViewExtensions = GEngine->ViewExtensions->GatherActiveExtensions(FSceneViewExtensionContext(ViewFamily.Scene));
			for (const FSceneViewExtensionRef& Extension : ViewFamily.ViewExtensions)
			{
				Extension->SetupViewFamily(ViewFamily);
				Extension->SetupView(ViewFamily, *View);
			}
			GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
			Canvas.Flush_GameThread();
		}
		FlushRenderingCommands();

		TArray<FLinearColor> Pixels;
		FReadSurfaceDataFlags ReadFlags(RCM_MinMax);
		ReadFlags.SetLinearToGamma(false);
		const bool bRead = RenderTargetResource->ReadLinearColorPixels(Pixels, ReadFlags, FIntRect(0, 0, Size, Size));
		RenderTarget->ReleaseResource();
		RenderTarget->MarkAsGarbage();

		if (!bRead || Pixels.Num() != Size * Size)
		{
			OutError = FString::Printf(TEXT("could not read back the %d x %d thumbnail"), Size, Size);
			return false;
		}
		return Private::WriteFiles(Pixels, Size, ExrPath, OutError);
	}
}
