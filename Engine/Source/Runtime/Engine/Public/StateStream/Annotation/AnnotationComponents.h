// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "HitProxies.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Math/Vector2D.h"
#include "PrimitiveComponentId.h"
#include "StateStream/Annotation/AnnotationEntity.h"

class UTexture2D;

namespace UE::StateStream::Annotation
{
	struct FTransformComponent
	{
		FTransform Transform;
		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(Transform)
	};

	struct FVisibilityComponent
	{
		/** Bit per editor view index, as FPrimitiveSceneProxy::HiddenEditorViews. */
		uint64 HiddenEditorViews = 0;

		/** Draw distance range; zero for no limit. */
		float MinDrawDistance = 0.0f;
		float MaxDrawDistance = 0.0f;

		/** Show flag index that must be set on the view, or INDEX_NONE. */
		int32 RequiredShowFlagIndex = INDEX_NONE;

		uint8 bVisibleInGame : 1 = true;
		uint8 bVisibleInEditor : 1 = true;
		uint8 bOnlyOwnerSee : 1 = false;
		uint8 bOwnerNoSee : 1 = false;
		uint8 bHiddenInSceneCapture : 1 = false;
		uint8 bVisibleInSceneCaptureOnly : 1 = false;

		/** Editor collision views hide annotations whose owner has no collision, as they hide primitives. */
		uint8 bCollisionEnabled : 1 = false;

		/** The owner is editor-only, so the annotation is hidden in editor views in game mode. */
		uint8 bOwnerEditorOnly : 1 = false;

		/** Tested against scene depth when set, drawn on top otherwise. */
		uint8 bDepthTest : 1 = true;
	};

	struct FEditorStateComponent
	{
		FLinearColor PrimitiveColor = FLinearColor::White;
		uint8 bSelected : 1 = false;
		uint8 bIndividuallySelected : 1 = false;
		uint8 bLevelInstanceEditing : 1 = false;
		uint8 bLocked : 1 = false;
		uint8 bDrawOnlyWhenSelected : 1 = false;
	};

	/** The editor's hover of the annotation, apart from FEditorStateComponent: a producer is handed the hover (PushHoveredToProxy) and keeps
	 *  no copy of it, so the editor state it writes whole would reset it. */
	struct FHoverStateComponent
	{
		/** Drawn with the editor's hover highlight */
		uint8 bHovered : 1 = false;
	};

	/** Everything derived from who the annotation belongs to. Optional: ownerless annotations leave it unset. */
	struct FOwnerComponent
	{
		/** The primitive the editor hides or inspects alongside the annotation, matched against the view's hidden and show-only sets. */
		FPrimitiveComponentId OwnerPrimitiveId;

		/** Owning actor ids, for owner-only-see and owner-no-see. */
		TArray<uint32> ActorOwners;

		/** Id of a hit proxy the producer owns and releases with the entity; stream history outlives the entity and is torn down on the render thread. */
		FHitProxyId HitProxyId;
	};

	/** A camera-facing icon at the transform's origin, scaled by the transform's maximum axis scale. */
	struct FSpriteComponent
	{
		/** Producers guarantee the texture outlives the entity. */
		UTexture2D* Texture = nullptr;

		/** Texel rectangle drawn; a zero size takes the texture's full size on that axis. */
		FVector2f UV = FVector2f::ZeroVector;
		FVector2f UVSize = FVector2f::ZeroVector;

		FLinearColor Color = FLinearColor::White;
		float ScreenSize = 0.0025f;

		/** World units per texel, before the transform scale. */
		float Scale = 0.25f;
		float OpacityMaskRefVal = 0.5f;

		/** Resolved by the producer through UEngine::GetSpriteCategoryIndex; INDEX_NONE outside the editor. */
		int32 SpriteCategoryIndex = INDEX_NONE;

		uint8 bScreenSizeScaled : 1 = false;

		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(Color, Scale)
	};
}
