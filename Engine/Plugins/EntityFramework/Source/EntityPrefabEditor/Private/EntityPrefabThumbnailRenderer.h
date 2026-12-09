// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
	/** Preview a cooked prefab's generated class directly since there is no live UEntityPrefab to read camera settings from. */
	ENTITYPREFABEDITOR_API void SetGeneratedClass(UClass* GeneratedClass);

	ENTITYPREFABEDITOR_API void PrefabChanged(UEntityPrefab* Prefab);

protected:

	/* Begin FThumbnailPreviewScene */
	virtual void GetViewMatrixParameters(const float InFOVDegrees, FVector& OutOrigin, float& OutOrbitPitch, float& OutOrbitYaw, float& OutOrbitZoom) const override ;
	/* End FThumbnailPreviewScene */

	void CreatePreviewEntity();

private:
	/** Set only when previewing an editor (uncooked) prefab */
	TWeakObjectPtr<UEntityPrefab> CurrentPrefab;
	/** The entity class being previewed, either from a live prefab's GeneratedClass or a cooked generated class */
	TWeakObjectPtr<UClass> CurrentGeneratedClass;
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
	void OnBlueprintGeneratedClassUnloaded(UBlueprintGeneratedClass* BlueprintGeneratedClass);

private:
	TClassInstanceThumbnailScene<FEntityPrefabThumbnailScene, 1> ThumbnailScenes;
};
