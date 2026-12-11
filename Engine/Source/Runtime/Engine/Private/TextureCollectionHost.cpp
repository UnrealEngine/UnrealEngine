// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/Engine.h"
#include "Engine/ITextureCollectionHost.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCollection.h"

#if WITH_EDITOR
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialUpdateContext.h"
#include "MaterialShared.h"
#include "ObjectCacheContext.h"
#endif

static struct FEngineTextureCollectionHost final : ITextureCollectionHost
{
	FEngineTextureCollectionHost()
	{
		UTextureCollection::SetHost(this);
	}

	virtual UTexture* GetDefaultTexture() override
	{
		return GEngine->DefaultTexture;
	}

#if WITH_EDITOR
	virtual void NotifyMaterials(UTextureCollection& Collection) override
	{
		FMaterialUpdateContext UpdateContext;
		FObjectCacheContextScope ObjectCache;

		// Notify any material that uses this texture
		TSet<UMaterial*> BaseMaterialsThatUseThisTexture;
		for (UMaterialInterface* MaterialInterface : ObjectCache.GetContext().GetMaterialsAffectedByTextureCollection(&Collection))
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
		for (TSet<UMaterial*>::TConstIterator It(BaseMaterialsThatUseThisTexture); It; ++It)
		{
			(*It)->PostEditChange();
		}
	}
#endif
} GEngineTextureCollectionHost;
