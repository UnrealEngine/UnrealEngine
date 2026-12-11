// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/TextureCollection.h"

#include "Engine/ITextureCollectionHost.h"
#include "Engine/Texture.h"
#include "GlobalRenderResources.h"
#include "RenderingAvailable.h"
#include "RenderingThread.h"
#include "ShaderPlatformConfig.h"
#include "Textures/TextureResource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextureCollection)

#define LOCTEXT_NAMESPACE "UTextureCollection"

static ITextureCollectionHost* GTextureCollectionHost = nullptr;

FTextureCollectionResource::FTextureCollectionResource(UTextureCollection* InParent)
{
	CollectionName = InParent->GetFName();
}

bool FTextureCollectionResource::GetVirtualPackedUniform(UE::HLSL::FIndirectVirtualTextureUniform& OutUniform) const
{
	return false;
}

bool FTextureCollectionResource::GetVirtualResources(FRHIShaderResourceView*& OutCollection, FRHITexture*& OutPageTable, FRHIShaderResourceView*& OutPhysicalTexture) const
{
	OutCollection = nullptr;
	OutPageTable = nullptr;
	OutPhysicalTexture = nullptr;
	return false;
}

bool FTextureCollectionResource::GetVirtualProducerHandle(FVirtualTextureProducerHandle& OutHandle) const
{
	return false;
}

FBindlessTextureCollectionResource::FBindlessTextureCollectionResource(UTextureCollection* InParent) : FTextureCollectionResource(InParent)
{
	TConstArrayView<TObjectPtr<UTexture>> ParentTextures = InParent->Textures;
	InputTextureResources.Reserve(ParentTextures.Num());

	for (TObjectPtr<UTexture> Texture : ParentTextures)
	{
		// TODO: figure out what we do with null textures
		UTexture* ActualTexture = Texture != nullptr ? (UTexture*)Texture : (GTextureCollectionHost ? GTextureCollectionHost->GetDefaultTexture() : nullptr);
		InputTextureResources.Emplace(ActualTexture ? ActualTexture->GetResource() : nullptr);
	}
}

void FBindlessTextureCollectionResource::InitRHI(FRHICommandListBase& RHICmdList)
{
	TArray<FRHIResourceCollectionMember> CollectionMembers;
	CollectionMembers.Reserve(InputTextureResources.Num());

	for (FTextureResource* TextureResource : InputTextureResources)
	{
		if (FRHITextureReference* TextureReference = TextureResource ? TextureResource->GetTextureReference() : nullptr)
		{
			CollectionMembers.Emplace(TextureReference);
		}
		else
		{
			// No texture and no default texture from the host; the RHI does not accept a null member
			CollectionMembers.Emplace(GBlackTexture->TextureRHI.GetReference());
		}
	}

	ResourceCollectionRHI = RHICmdList.CreateResourceCollection(CollectionMembers);
}

void FBindlessTextureCollectionResource::ReleaseRHI()
{
	
}

#if WITH_EDITOR
void UTextureCollection::NotifyMaterials()
{
	if (GTextureCollectionHost)
	{
		GTextureCollectionHost->NotifyMaterials(*this);
	}
}

void UTextureCollection::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	UpdateResource();
}

// The collection resource captures its member textures' resources when it is created.
static UE::RenderCore::FOnRenderingAvailableRegistration GTextureCollectionsRenderingAvailable(ERenderingAvailablePhase::DerivedResources, []()
{
	UE::RenderCore::RedoForAllObjects<UTextureCollection>([](UTextureCollection& Collection)
	{
		if (!Collection.GetResource())
		{
			Collection.UpdateResource(false);
		}
	});
});
#endif // WITH_EDITOR

void UTextureCollection::PostLoad()
{
	Super::PostLoad();

	if (!IsTemplate())
	{
		// Make sure all referenced textures are PostLoad-ed before we start accessing them in UpdateResource()
		for (UTexture* Texture : this->Textures)
		{
			if (Texture)
			{
				Texture->ConditionalPostLoad();
			}
		}

		UpdateResource(false);
	}
}

void UTextureCollection::SetHost(ITextureCollectionHost* Host)
{
	GTextureCollectionHost = Host;
}

void UTextureCollection::SetResource(FTextureCollectionResource* InResource)
{
	check (!IsInActualRenderingThread() && !IsInRHIThread());

	PrivateResource = InResource;
	ENQUEUE_RENDER_COMMAND(SetResourceRenderThread)([this, InResource](FRHICommandListImmediate& RHICmdList)
	{
		PrivateResourceRenderThread = InResource;
	});
}

FTextureCollectionResource* UTextureCollection::GetResource() const
{
	if (IsInParallelGameThread() || IsInGameThread() || IsInSlateThread() || IsInAsyncLoadingThread())
	{
		return PrivateResource;
	}

	if (IsInParallelRenderingThread() || IsInRHIThread())
	{
		return PrivateResourceRenderThread;
	}

	ensureMsgf(false, TEXT("Attempted to access a texture resource from an unkown thread."));
	return nullptr;
}

FTextureCollectionResource* UTextureCollection::GetResource()
{
	if (IsInParallelGameThread() || IsInGameThread() || IsInSlateThread() || IsInAsyncLoadingThread())
	{
		return PrivateResource;
	}

	if (IsInParallelRenderingThread() || IsInRHIThread())
	{
		return PrivateResourceRenderThread;
	}

	ensureMsgf(false, TEXT("Attempted to access a texture resource from an unkown thread."));
	return nullptr;
}

FTextureCollectionResource* UTextureCollection::CreateResource()
{
	// TODO: christopher.waters - We should add a way to query the RHI to see if bindless is enabled.
	ERHIBindlessConfiguration BindlessResourcesConfig = FShaderPlatformConfig::GetBindlessConfiguration(GMaxRHIShaderPlatform);
	if (BindlessResourcesConfig == ERHIBindlessConfiguration::Disabled || !GRHIGlobals.bSupportsBindless)
	{
		return nullptr;
	}

	return new FBindlessTextureCollectionResource(this);
}

void UTextureCollection::ReleaseResource()
{
	if (PrivateResource)
	{
		check(!IsInActualRenderingThread() && !IsInRHIThread());

		// Free the resource.
		ENQUEUE_RENDER_COMMAND(DeleteResource)([this, ToDelete = PrivateResource](FRHICommandListImmediate& RHICmdList)
		{
			PrivateResourceRenderThread = nullptr;
			ToDelete->ReleaseResource();
			delete ToDelete;
		});
		PrivateResource = nullptr;
	}
}

void UTextureCollection::UpdateResource(bool bNotifyMaterials)
{
	// Release the existing texture resource.
	ReleaseResource();

	// Dedicated servers have no texture internals
	if (!FApp::CanEverRender() || HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	if (FTextureCollectionResource* NewResource = CreateResource())
	{
		LLM_SCOPE(ELLMTag::Textures);

		PrivateResource = NewResource;
#if RHI_ENABLE_RESOURCE_INFO
		NewResource->SetOwnerName(FName(GetPathName()));
#endif

		ENQUEUE_RENDER_COMMAND(SetTextureCollectionResource)([this, NewResource](FRHICommandListImmediate& RHICmdList)
		{
			PrivateResourceRenderThread = NewResource;
			NewResource->InitResource(RHICmdList);
		});
	}
	else
	{
		SetResource(nullptr);
	}

#if WITH_EDITOR
	if (bNotifyMaterials)
	{
		NotifyMaterials();
	}
#endif // WITH_EDITOR
}

#undef LOCTEXT_NAMESPACE
