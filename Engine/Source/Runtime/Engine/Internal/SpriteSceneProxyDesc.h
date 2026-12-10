// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "PrimitiveSceneProxyDesc.h"
#include "UObject/NameTypes.h"

#define UE_API ENGINE_API

class FPrimitiveSceneProxy;
class UBillboardComponent;
class UTexture2D;

namespace UE::Sprite
{
	/** Screen fraction a screen-size-scaled sprite holds, and the value UBillboardComponent authors by default. */
	constexpr float DefaultScreenSize = 0.0025f;
}

/**
 * Everything the sprite scene proxy reads at construction, so a caller that has no UBillboardComponent can still build one.
 * InitializeFromBillboardComponent seeds it from a component.
 * The sprite fields below default as UBillboardComponent authors them; the FPrimitiveSceneProxyDesc base keeps its own defaults,
 * so a componentless caller sets bIsHidden and bUseEditorCompositing itself to match a billboard.
 */
struct FSpriteSceneProxyDesc : public FPrimitiveSceneProxyDesc
{
	FSpriteSceneProxyDesc() = default;
	UE_API explicit FSpriteSceneProxyDesc(const UBillboardComponent* InComponent);

	UE_API void InitializeFromBillboardComponent(const UBillboardComponent* InComponent);

	/**
	 * A sprite draws with batched elements and no UMaterialInterface,
	 * so this reports none rather than asking the component the base looks for.
	 */
	UE_API virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;

	/**
	 * The texture drawn.
	 * A null one draws nothing.
	 */
	UTexture2D* Sprite = nullptr;

	/**
	 * Sub-rectangle of the texture to draw.
	 * A zero UL or VL takes the texture's full size on that axis.
	 */
	float U = 0.0f;
	float UL = 0.0f;
	float V = 0.0f;
	float VL = 0.0f;

	/** Screen fraction the sprite holds while bIsScreenSizeScaled is set. */
	float ScreenSize = UE::Sprite::DefaultScreenSize;

	/** The sprite is not drawn where the texture's opacity is below this. */
	float OpacityMaskRefVal = 0.5f;

	/**
	 * Uniform scale of the transform the sprite draws at.
	 * A billboard component uses absolute scale, so this is its own scale rather than its attach parent's.
	 */
	float TransformScale = 1.0f;

	/** Multiplier the owner applies on top of TransformScale; AActor::SpriteScale on the component path. */
	float SpriteScale = 1.0f;

	/** Tint the sprite draws with before the selection and hover highlights replace it. */
	FLinearColor Color = FLinearColor::White;

	/** Keep the sprite the same size on screen as the view zooms out. */
	bool bIsScreenSizeScaled = false;

	/** A locked actor draws its sprite red. */
	bool bIsActorLocked = false;

#if WITH_EDITORONLY_DATA
	/** Sprite category, which gates the sprite per view through FSceneView::SpriteCategoryVisibility. */
	FName SpriteCategory;

	/** Whether the sprite follows the global editor arrow scale. */
	bool bUseInEditorScaling = true;

	/** The global editor scale, UBillboardComponent::EditorScale. */
	float EditorScale = 1.0f;
#endif // WITH_EDITORONLY_DATA
};

/**
 * Builds the sprite scene proxy the desc describes, transferring ownership to the caller.
 * The only way for another engine module, through this Internal header, to get a billboard proxy with no UBillboardComponent behind it.
 */
UE_API FPrimitiveSceneProxy* CreateSpriteSceneProxy(const FSpriteSceneProxyDesc& InDesc);

#undef UE_API
