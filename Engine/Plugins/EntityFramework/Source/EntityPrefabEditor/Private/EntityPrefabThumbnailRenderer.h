// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "ThumbnailRendering/DefaultSizedThumbnailRenderer.h"
#include "ThumbnailHelpers.h"
#include "EntityPrefabThumbnailRenderer.generated.h"

class UEntityPrefab;
class FCanvas;
class FRenderTarget;


class USceneThumbnailInfo;

namespace verse
{
	class entity;
}

class FEntityPrefabThumbnailScene : public FThumbnailPreviewScene
{
public:
	ENTITYPREFABEDITOR_API FEntityPrefabThumbnailScene();

	ENTITYPREFABEDITOR_API void SetPrefab(UEntityPrefab* Prefab);

	ENTITYPREFABEDITOR_API void PrefabChanged(UEntityPrefab* Prefab);

protected:

	/* Begin FThumbnailPreviewScene */
	virtual void GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const override ;
	/* End FThumbnailPreviewScene */

	void CreatePreviewEntity();

private:
	TWeakObjectPtr<UEntityPrefab> CurrentPrefab;
	TWeakObjectPtr<verse::entity> CurrentEntity;
};


UCLASS(config=Editor,MinimalAPI)
class UEntityPrefabThumbnailRenderer : public UDefaultSizedThumbnailRenderer
{
	GENERATED_UCLASS_BODY()

	// Begin UThumbnailRenderer Object
	ENTITYPREFABEDITOR_API virtual bool CanVisualizeAsset(UObject* Object) override;
	ENTITYPREFABEDITOR_API virtual void Draw(UObject* Object, int32 X, int32 Y, uint32 Width, uint32 Height, FRenderTarget* RenderTarget, FCanvas* Canvas, bool bAdditionalViewFamily) override;
	// End UThumbnailRenderer Object

	// UObject implementation
	ENTITYPREFABEDITOR_API virtual void BeginDestroy() override;
	// End UObject implementation

	static void PrefabChanged(UEntityPrefab* Prefab);

private:

	void OnBlueprintUnloaded(UBlueprint* Blueprint);

private:
	TClassInstanceThumbnailScene<FEntityPrefabThumbnailScene, 1> ThumbnailScenes;
};
