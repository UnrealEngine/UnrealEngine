// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "MassEngineDecalFragments.generated.h"

class UMaterialInterface;

namespace UE::Mass::Signals
{
	/**
	 * An authored decal property changed: size, sort order, color and fade screen size update the live render state in place.
	 * A change that cannot apply in place (material, draw flags, the fade timing or spawn time of a fading decal) rebuilds the render state instead.
	 * The decal equivalent of MeshVisualPropertyChanged.
	 */
	inline const FName DecalVisualPropertyChanged = FName(TEXT("DecalVisualPropertyChanged"));

	/**
	 * A decal property changed that only applies when the render state is created (the material, the draw flags), so it is destroyed and rebuilt.
	 * The decal equivalent of LightRenderStateInvalidated.
	 * RenderStateDirty is the primitive sweep and never reaches a decal.
	 */
	inline const FName DecalRenderStateInvalidated = FName(TEXT("DecalRenderStateInvalidated"));
} // UE::Mass::Signals

/**
 * Const shared fragment holding everything that defines a decal's look.
 *
 * The split with FMassDecalInstanceFragment follows what the renderer batches on.
 * The decal sort key (DecalSortKey::MakeProjectedDecalKey, DecalSceneExtension.h) orders on SortOrder, the blend desc, the material, then a per primitive tie break.
 * DecalMaterial decides the material and the blend desc, and SortOrder is a key of its own, so both force separate batches and belong here.
 * The fade fields are applied per decal by the draw loop, but they describe the look and rarely vary per instance, so they are shared too.
 *
 * Republished by the producer with DecalVisualPropertyChanged, which applies in place what the live proxy accepts and rebuilds it otherwise.
 * DecalRenderStateInvalidated always rebuilds.
 * A producer replacing this fragment on a live entity must swap with EMassSharedFragmentSwapNotification::Silent, then raise the signal.
 * A notifying swap is reported as a removal and strips the decal's render state.
 */
USTRUCT()
struct FMassDecalFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	/**
	 * Must be a material whose domain is MD_DeferredDecal.
	 * Anything else is replaced with the engine default decal material, so a mis-authored fragment renders visibly wrong.
	 */
	UPROPERTY(EditAnywhere, Category = Decal)
	TObjectPtr<UMaterialInterface> DecalMaterial = nullptr;

	/**
	 * Half-extents of the decal's projection box, matching UDecalComponent::DecalSize.
	 * Projection runs along the entity's +X axis, so a decal on the ground pitches -90 as ADecalActor does.
	 * Per-instance size needs no fragment: the final transform scales the entity transform by this, so FTransformFragment's scale varies size.
	 */
	UPROPERTY(EditAnywhere, Category = Decal)
	FVector DecalSize = FVector(128.0f, 256.0f, 256.0f);

	/**
	 * Decals with a larger sort order draw on top.
	 * Part of the renderer's sort key, hence shared.
	 */
	UPROPERTY(EditAnywhere, Category = Decal)
	int32 SortOrder = 0;

	/** Screen size at which the decal starts fading out. */
	UPROPERTY(EditAnywhere, Category = Decal)
	float FadeScreenSize = 0.01f;

	/**
	 * Seconds the decal takes to fade out, measured from each entity's own FMassDecalInstanceFragment spawn time.
	 * Zero means never fade and is the default: a zero duration disables the fade out in the decal instance data (FDecalLifetimeFade).
	 * The fade does not end the decal: unlike UDecalComponent, nothing destroys it, and a faded-out proxy is still culled, sorted and drawn.
	 * The producer destroys the entity once the spawn time plus FadeStartDelay plus FadeDuration has passed.
	 */
	UPROPERTY(EditAnywhere, Category = Decal)
	float FadeDuration = 0.0f;

	UPROPERTY(EditAnywhere, Category = Decal)
	float FadeStartDelay = 0.0f;

	UPROPERTY(EditAnywhere, Category = Decal)
	float FadeInDuration = 0.0f;

	UPROPERTY(EditAnywhere, Category = Decal)
	float FadeInStartDelay = 0.0f;

	/**
	 * Both default true, unlike FDecalDesc's own members.
	 * The decal primitive consults bDrawInEditor for editor views and bDrawInGame otherwise, and bDrawInEditor only under WITH_EDITOR.
	 * Under WITH_EDITOR it also hides a decal without bDrawInEditor in a non-game-view editor viewport that has the Game show flag set.
	 * A decal that cannot draw in any view of the build (both clear, or bDrawInGame clear without WITH_EDITOR) gets no proxy at all.
	 */
	UPROPERTY(EditAnywhere, Category = Decal)
	uint8 bDrawInGame : 1 = true;

	UPROPERTY(EditAnywhere, Category = Decal)
	uint8 bDrawInEditor : 1 = true;
};

/**
 * Per-entity decal data, holding only what the low-level decal system varies per decal.
 *
 * DecalColor is outside the renderer's decal sort key, set per decal in the draw loop, and rewritable in place on the live decal instance.
 * It is the decal equivalent of per-instance custom data on an ISM.
 *
 * SpawnTimeSeconds seeds the proxy's fading parameters, so sharing it would make every decal in a batch fade in lockstep.
 *
 * Republished by the producer with DecalVisualPropertyChanged.
 * The live proxy takes DecalColor in place, and a SpawnTimeSeconds change rebuilds a proxy with a fade armed or being armed.
 */
USTRUCT()
struct FMassDecalInstanceFragment : public FMassFragment
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Decal)
	FLinearColor DecalColor = FLinearColor::White;

	/** World seconds this decal was placed, the origin for its fade. */
	UPROPERTY(EditAnywhere, Category = Decal)
	float SpawnTimeSeconds = 0.0f;
};

/**
 * Marks a decal entity whose create pass has run, whether or not it produced a proxy.
 * Distinct from FMassSceneProxyCreatedTag so a decal beside a mesh is gated apart from it (see FMassRenderStateHelper::GetSceneProxyCreatedTagType).
 * A plain tag: the create pass relies on the archetype-level exclusion, which a sparse tag would not give it.
 */
USTRUCT()
struct FMassDecalSceneProxyCreatedTag : public FMassTag
{
	GENERATED_BODY()
};
