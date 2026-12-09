// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Engine/Texture2D.h"
#include "Math/Color.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::InteractiveVisualizers
{
	class IVisualizer;
}

namespace UE::InteractiveVisualizers::Entity
{

struct FComponentIconVisualizerParams
{
	/** Loaded asset or texture built at runtime. */
	TStrongObjectPtr<UTexture2D> Icon;

	FLinearColor Color = FLinearColor::White;

	/** As FSpriteSceneProxy: half extents are 0.25 * SpriteScale * texture size. */
	float SpriteScale = 1.0f;

	/** Draws only in views with the Entity Icons show flag on. */
	bool bUseEntityIconsShowFlag = false;

	/** Sprites show category hiding the icon, as FSpriteCategoryInfo::Category on an actor sprite. None: no category. */
	FName SpriteCategory;

	/** The row is a transform component standing for every entity using it: drawn while hidden, and a click selects the first visible one. */
	bool bStandsForSharedTransform = false;
};

/** Makes a visualizer drawing an editor sprite-like icon at the component's entity. Clicking it selects the entity. */
ENTITYINTERACTIVEVISUALIZERS_API TSharedRef<UE::InteractiveVisualizers::IVisualizer> MakeComponentIconVisualizer(
	UE::Editor::DataStorage::RowHandle Row, const FComponentIconVisualizerParams& Params);

} // namespace UE::InteractiveVisualizers::Entity
