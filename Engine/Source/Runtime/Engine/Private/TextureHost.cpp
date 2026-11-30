// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/TextureHost.h"

#include "ContentStreaming.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "Rendering/StreamableTextureResource.h"
#include "Streaming/TextureStreamingHelpers.h"
#include "TextureResource.h"

#if WITH_EDITORONLY_DATA
#include "EditorFramework/AssetImportData.h"
#include "TextureImportData.h"
#include "UObject/AssetRegistryTagsContext.h"
#endif

#if WITH_EDITOR
#include "AssetCompilingManager.h"
#include "Engine/Engine.h"
#include "Engine/RendererSettings.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "ObjectCacheContext.h"
#include "ObjectCacheEventSink.h"
#include "TextureCompiler.h"
#endif

// This is used to prevent the PostEditChange to automatically update the material dependencies & material context, in some case we want to manually control this
// to be more efficient.
ENGINE_API bool GDisableAutomaticTextureMaterialUpdateDependencies = false;

static struct FEngineTextureHost final : ITextureHost
{
	FEngineTextureHost()
	{
		UTexture::SetHost(this);
	}

	virtual const UTextureLODSettings* GetActiveLODSettings() override
	{
		return UDeviceProfileManager::Get().GetActiveProfile()->GetTextureLODSettings();
	}

	virtual bool IsStreamingEnabled() override
	{
		return IStreamingManager::Get().IsRenderAssetStreamingEnabled(EStreamableRenderAssetType::Texture);
	}

	virtual void ForceUpdateStreaming() override
	{
		if (!IStreamingManager::HasShutdown())
		{
#if 0
// For test purposes only.
			static int32 MipCount = 14;
			MipCount--;
			if (MipCount < 9)
			{
				MipCount = 14;
			}
			UTexture2D::SetMinTextureResidentMipCount(MipCount);
#endif

			// Make sure we iterate over all textures by setting it to high value.
			IStreamingManager::Get().SetNumIterationsForNextFrame( 100 );
			// Update resource streaming with updated texture LOD bias/ max texture mip count.
			IStreamingManager::Get().UpdateResourceStreaming( 0 );
			// Block till requests are finished.
			IStreamingManager::Get().BlockTillAllRequestsFinished();
		}
	}

	virtual void OnLoaded(UTexture& Texture) override
	{
#if UE_WITH_TEXTURE_USAGE_CSV_STATS
		if (UE::TextureUsageCsvStats::IsEnabled())
		{
			UE::TextureUsageCsvStats::OnTextureLoaded(&Texture);
		}
#endif
	}

	virtual void OnDestroyed(UTexture& Texture) override
	{
#if UE_WITH_TEXTURE_USAGE_CSV_STATS
		if (UE::TextureUsageCsvStats::IsEnabled())
		{
			UE::TextureUsageCsvStats::OnTextureDestroyed(&Texture);
		}
#endif
	}

	virtual EPixelFormat GetPixelFormat(const FStreamableTextureResource& Resource) override
	{
		return Resource.GetPixelFormat();
	}

	virtual FStreamableRenderResourceState GetPostInitState(const FStreamableTextureResource& Resource) override
	{
		return Resource.GetPostInitState();
	}

	virtual void GetVirtualTextureInfo(const FVirtualTexture2DResource& Resource, uint32& OutTileSize, uint32& OutNumMips) override
	{
		OutTileSize = Resource.GetTileSize();
		OutNumMips = Resource.GetNumMips();
	}

#if WITH_EDITORONLY_DATA
	virtual void GetAssetRegistryTags(const UTexture& Texture, FAssetRegistryTagsContext Context) override
	{
		if (const UAssetImportData* AssetImportData = Texture.GetPartial<FTextureImportData>().AssetImportData)
		{
			Context.AddTag(UObject::FAssetRegistryTag(UObject::SourceFileTagName(), AssetImportData->GetSourceData().ToJson(), UObject::FAssetRegistryTag::TT_Hidden));
		}
	}
#endif

#if WITH_EDITOR
	virtual void FinishCompilation(UTexture& Texture) override
	{
		FTextureCompilingManager::Get().FinishCompilation({ &Texture });
	}

	virtual void MarkCompilationAsCanceled(UTexture& Texture) override
	{
		FAssetCompilingManager::Get().MarkCompilationAsCanceled({ &Texture });
	}

	virtual TArray<UTexture*> GetTexturesAffectedByTexture(UTexture& Texture) override
	{
		FObjectCacheContextScope ObjectCache;
		TArray<UTexture*> Textures;
		for (UTexture* AffectedTexture : ObjectCache.GetContext().GetTexturesAffectedByTexture(&Texture))
		{
			Textures.Add(AffectedTexture);
		}
		return Textures;
	}

	virtual void NotifyCompositeTextureChanged(UTexture& Texture) override
	{
		FObjectCacheEventSink::NotifyCompositeTextureChanged_Concurrent(&Texture);
	}

	virtual void UpdateDependentMaterials(UTexture& Texture) override
	{
		if (GDisableAutomaticTextureMaterialUpdateDependencies)
		{
			return;
		}

		FObjectCacheContextScope ObjectCache;
		TArray<UMaterial*> MaterialsToUpdate;
		TSet<UMaterial*> BaseMaterialsThatUseThisTexture;
		for (UMaterialInterface* MaterialInterface : ObjectCache.GetContext().GetMaterialsAffectedByTexture(&Texture))
		{
			UMaterial* Material = MaterialInterface->GetMaterial();
			bool MaterialAlreadyCompute = false;
			BaseMaterialsThatUseThisTexture.Add(Material, &MaterialAlreadyCompute);
			if (!MaterialAlreadyCompute)
			{
				if (Material->NeedsRecompileForTextureEdit(&Texture))
				{
					MaterialsToUpdate.Add(Material);
					Material->UpdateMaterialShaderCacheAndTextureReferences();
				}
			}
		}

		if (MaterialsToUpdate.Num())
		{
			FMaterialUpdateContext UpdateContext;

			for (UMaterial* MaterialToUpdate: MaterialsToUpdate)
			{
				UpdateContext.AddMaterial(MaterialToUpdate);
			}
		}
	}

	virtual void NotifyMaterials(UTexture& Texture, bool bInvalidatesShaders) override
	{
		// Create a material update context to safely update materials.
		{
			FMaterialUpdateContext UpdateContext;

			// Notify any material that uses this texture
			FObjectCacheContextScope ObjectCache;
			TSet<UMaterial*> BaseMaterialsThatUseThisTexture;
			for (UMaterialInterface* MaterialInterface : ObjectCache.GetContext().GetMaterialsAffectedByTexture(&Texture))
			{
				UpdateContext.AddMaterialInterface(MaterialInterface);
				// This is a bit tricky. We want to make sure all materials using this texture are
				// updated. Materials are always updated. Material instances may also have to be
				// updated and if they have static permutations their children must be updated
				// whether they use the texture or not! The safe thing to do is to add the instance's
				// base material to the update context causing all materials in the tree to update.
				BaseMaterialsThatUseThisTexture.Add(MaterialInterface->GetMaterial());
			}

			// Go ahead and update any base materials that need to be.
			if (bInvalidatesShaders)
			{
				for (TSet<UMaterial*>::TConstIterator It(BaseMaterialsThatUseThisTexture); It; ++It)
				{
					(*It)->PostEditChange();
				}
			}
			else
			{
				FPropertyChangedEvent EmptyPropertyUpdateStruct(nullptr);
				for (TSet<UMaterial*>::TConstIterator It(BaseMaterialsThatUseThisTexture); It; ++It)
				{
					(*It)->PostEditChangePropertyInternal(EmptyPropertyUpdateStruct, UMaterial::EPostEditChangeEffectOnShaders::DoesNotInvalidate);
				}
			}
		}
	}

	virtual FVector2D GetWhiteChromaticityCoordinate() override
	{
		return GetDefault<URendererSettings>()->WhiteChromaticityCoordinate;
	}

	virtual bool IsAutosaving() override
	{
		return GEngine && GEngine->IsAutosaving();
	}
#endif
} GEngineTextureHost;
