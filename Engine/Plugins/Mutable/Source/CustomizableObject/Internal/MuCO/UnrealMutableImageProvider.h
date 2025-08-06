// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuCO/BoneNames.h"
#include "MuR/Image.h"
#include "MuR/System.h"
#include "Tasks/Task.h"

class UModelResources;
class UTexture;
class USkeletalMesh;

/** Implementation of a mutable core provider for image parameters that are application-specific. */
class FUnrealMutableResourceProvider : public mu::FExternalResourceProvider
{
public:
	CUSTOMIZABLEOBJECT_API FUnrealMutableResourceProvider(const TSharedRef<FBoneNames>& InBoneNames);
	
	// mu::ExternalResourceProvider interface
	// Thread: worker
	CUSTOMIZABLEOBJECT_API virtual TTuple<UE::Tasks::FTask, TFunction<void()>> GetImageAsync(UTexture* Texture, uint8 MipmapsToSkip, TFunction<void(TSharedPtr<mu::FImage>)>& ResultCallback) override;
	CUSTOMIZABLEOBJECT_API virtual TTuple<UE::Tasks::FTask, TFunction<void()>> GetReferencedImageAsync( int32 Id, uint8 MipmapsToSkip, TFunction<void(TSharedPtr<mu::FImage>)>& ResultCallback) override;
	CUSTOMIZABLEOBJECT_API virtual mu::FExtendedImageDesc GetImageDesc(UTexture* Texture) override;
	CUSTOMIZABLEOBJECT_API virtual TTuple<UE::Tasks::FTask, TFunction<void()>> GetMeshAsync(USkeletalMesh* SkeletalMesh, int32 LODIndex, int32 SectionIndex, TFunction<void(TSharedPtr<mu::FMesh>)>& ResultCallback) override;

#if WITH_EDITOR
	void CacheRuntimeReferencedImages(const TArray<TSoftObjectPtr<UTexture2D>>& RuntimeReferencedTextures);
#endif
	
private:
	static inline const mu::FImageDesc DUMMY_IMAGE_DESC = 
			mu::FImageDesc {mu::FImageSize(32, 32), mu::EImageFormat::RGBA_UByte, 1};

	/** This will be called if an image Id has been requested by Mutable core but it has not been provided by any provider. */
	static TSharedPtr<mu::FImage> CreateDummy();
	static mu::FExtendedImageDesc CreateDummyDesc();

#if WITH_EDITOR
	TArray<TStrongObjectPtr<UTexture>> Images;
#endif

#if WITH_EDITOR
	FCriticalSection RuntimeReferencedLock;
#endif

	TSharedRef<FBoneNames> BoneNames;
};
