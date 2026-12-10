// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "Templates/SubclassOf.h"
#include "ThumbnailHelpers.h"
#include "ThumbnailRendering/DefaultSizedThumbnailRenderer.h"

#include "DeformableAssetThumbnailRendererBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASETOOLS_API

class UChaosDeformableAssetBase;
class USkinnedMeshComponent;

/**
 * Minimal actor used to render previews of the deformable asset family.
 * The preview component is created on first use since its class depends on the asset family.
 */
UCLASS(MinimalAPI, Transient)
class AChaosDeformablePreviewActor : public AActor
{
	GENERATED_BODY()
public:
	USkinnedMeshComponent* GetPreviewComponent() const
	{
		return PreviewComponent;
	}

	/** Return the preview component, creating it with the given class if it doesn't exist yet. */
	USkinnedMeshComponent* GetOrCreatePreviewComponent(TSubclassOf<USkinnedMeshComponent> ComponentClass);

private:
	UPROPERTY()
	TObjectPtr<USkinnedMeshComponent> PreviewComponent;
};

namespace UE::Chaos::DeformableAssetBase
{
	/**
	 * Preview scene for a deformable asset family thumbnail.
	 */
	class FThumbnailScene : public FThumbnailPreviewScene
	{
	public:
		FThumbnailScene();

		/** Set the asset to preview, or nullptr to clear it. */
		void SetAsset(UChaosDeformableAssetBase* Asset, TSubclassOf<USkinnedMeshComponent> ComponentClass);

		virtual void GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const override;

	private:
		AChaosDeformablePreviewActor* PreviewActor = nullptr;
	};
}

/**
 * Renders a preview scene to be used as a thumbnail for the deformable asset family.
 * Derived renderers only supply the component class used to render their assets.
 */
UCLASS(Abstract, MinimalAPI)
class UChaosDeformableAssetThumbnailRendererBase : public UDefaultSizedThumbnailRenderer
{
	GENERATED_BODY()

public:
	UE_API virtual void Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* Viewport, FCanvas* Canvas, bool bAdditionalViewFamily) override;
	virtual bool CanVisualizeAsset(UObject* Object) override;
	UE_API virtual EThumbnailRenderFrequency GetThumbnailRenderFrequency(UObject* Object) const override;
	UE_API virtual void BeginDestroy() override;

protected:
	/** Return the component class used to render the assets of this renderer. */
	virtual TSubclassOf<USkinnedMeshComponent> GetPreviewComponentClass() const
	PURE_VIRTUAL(UChaosDeformableAssetThumbnailRendererBase::GetPreviewComponentClass, return nullptr;);

private:
	TObjectInstanceThumbnailScene<UE::Chaos::DeformableAssetBase::FThumbnailScene, 128> ThumbnailSceneCache;
};

#undef UE_API
