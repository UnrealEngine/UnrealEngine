// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/PimplPtr.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class IToolsContextRenderAPI;
class UCharacterEditTattooBuilderTool;
class USkinnedMeshComponent;
class UTexture2D;
struct FCharacterTattooBuilderLayer;

/**
 * Hover ghost of the armed artwork, Quality.HoverGhostMode:
 * - "Patch": the tool's GetStampPreviewMesh("Hover", ...) drawn as a dynamic mesh with the ghost MID (Artwork, Opacity, facing fade),
 *   no back-face culling; the last compatible mesh stays while a newer one computes.
 * - "Projector": the ghost MID as OverlayMaterial on the skin components, projector frame as parameters (restored on Clear/Shutdown).
 */
class FCharacterTattooBuilderHoverGhost
{
public:
	/** Preview slot name used with UCharacterEditTattooBuilderTool::GetStampPreviewMesh. */
	static const FName PreviewSlot;

	explicit FCharacterTattooBuilderHoverGhost(TNotNull<UCharacterEditTattooBuilderTool*> InModel);
	~FCharacterTattooBuilderHoverGhost();

	/** Shows InStampLayer (a stamp not in the state) under the cursor; called every hover sample. */
	void Update(const FCharacterTattooBuilderLayer& InStampLayer, TArrayView<const TWeakObjectPtr<USkinnedMeshComponent>> InSkinComponents);
	/** Hides the ghost (off-skin, disarmed). Projector mode restores the overlay materials. */
	void Clear();
	/** Patch mode draw. */
	void Render(IToolsContextRenderAPI* InRenderAPI);
	bool IsVisible() const;

private:
	/** Material instance, last mesh, overlay bookkeeping. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
