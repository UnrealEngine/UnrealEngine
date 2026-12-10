// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Math/Color.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "MassEngineSpriteFragments.generated.h"

class UTexture2D;

namespace UE::MassEngine::Sprite
{
	/**
	 * UE::Sprite::DefaultScreenSize, which lives in an Engine/Internal header this public header cannot include.
	 * The sprite render state asserts the two agree.
	 */
	constexpr float DefaultScreenSize = 0.0025f;
}

#if WITH_EDITOR
namespace UE::Mass::Signals
{
	/**
	 * The editor sprite's visualization state changed in a way that only applies when the render state is created (hidden in editor).
	 * Only the sprite kind handles it, so a sprite rebuild never reaches a mesh on the same entity the way RenderStateDirty does.
	 */
	inline const FName EditorSpriteVisualizationChanged = FName(TEXT("EditorSpriteVisualizationChanged"));
} // UE::Mass::Signals
#endif // WITH_EDITOR

/**
 * The editor icon an entity draws so it can be picked in a viewport, for entities that render no primitive of their own.
 *
 * A const shared fragment because FMassEntityManager::AddReferencedObjects reaches the shared fragments and not the plain ones:
 * a TObjectPtr on a plain fragment would not keep the texture alive while the sprite scene proxy holds it raw.
 * Every field is consumed when the sprite desc is built or rebuilt, never by a per-frame processor.
 * Selection and hidden-in-editor state are not here: they change often and live in FMassEditorSpriteVisualizationFragment,
 * so republishing them never touches the icon.
 *
 * Editor-only by construction: the sprite render state is compiled and its kind registered only WITH_EDITOR.
 * The struct itself stays unconditional, as FMassEditorVisualizationFragment does, so the type exists in every configuration.
 */
USTRUCT()
struct FMassEditorSpriteFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	/**
	 * The icon drawn.
	 * Without one the entity gets no sprite primitive and stays unpickable.
	 */
	UPROPERTY(EditAnywhere, Category = Sprite)
	TObjectPtr<UTexture2D> Sprite = nullptr;

	/** Category the editor's per-view sprite visibility toggles key on, matching UBillboardComponent::SpriteInfo. */
	UPROPERTY(EditAnywhere, Category = Sprite)
	FName SpriteCategory;

	/**
	 * Tint the icon draws with.
	 * The selection and hover highlights replace it while either applies.
	 */
	UPROPERTY(EditAnywhere, Category = Sprite)
	FLinearColor Color = FLinearColor::White;

	/** Screen fraction the icon holds while bIsScreenSizeScaled is set. */
	UPROPERTY(EditAnywhere, Category = Sprite)
	float ScreenSize = UE::MassEngine::Sprite::DefaultScreenSize;

	/**
	 * Uniform multiplier on the icon's drawn size.
	 * The equivalent of ULightComponentBase::GetEditorSpriteScale on the component path.
	 */
	UPROPERTY(EditAnywhere, Category = Sprite)
	float SpriteScale = 1.0f;

	/** Keep the icon the same size on screen as the view zooms out. */
	UPROPERTY(EditAnywhere, Category = Sprite)
	uint8 bIsScreenSizeScaled : 1 = false;
#endif // WITH_EDITORONLY_DATA
};

/**
 * Editor visualization state of an entity's sprite: rendered as selected, hidden in the editor.
 * Owned by the sprite publisher alone, the counterpart of the mesh's FMassEditorVisualizationFragment.
 * The editor selects and hides components individually, so a sprite beside a mesh must be able to disagree with it.
 * No level-instance editing state: the editor only drives that on mesh components.
 * Republished by the producer with the SelectionChanged or EditorSpriteVisualizationChanged signal.
 */
USTRUCT()
struct FMassEditorSpriteVisualizationFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	UPROPERTY(VisibleAnywhere, Category = Sprite)
	uint8 bShouldRenderSelected : 1 = false;
	UPROPERTY(VisibleAnywhere, Category = Sprite)
	uint8 bHiddenInEditor : 1 = false;
#endif // WITH_EDITORONLY_DATA
};

/**
 * Marks an entity whose editor sprite create pass has run, whether or not it produced a proxy.
 * Distinct from FMassSceneProxyCreatedTag so a sprite beside a mesh is gated apart from it
 * (see FMassRenderStateHelper::GetSceneProxyCreatedTagType).
 * A plain tag: the create pass relies on the archetype-level exclusion, which a sparse tag would not give it.
 */
USTRUCT()
struct FMassEditorSpriteSceneProxyCreatedTag : public FMassTag
{
	GENERATED_BODY()
};
