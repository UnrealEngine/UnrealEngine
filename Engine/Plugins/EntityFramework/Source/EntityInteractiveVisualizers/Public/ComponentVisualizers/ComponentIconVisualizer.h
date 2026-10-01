// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "Math/Color.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

namespace UE::InteractiveVisualizers
{
	class IVisualizer;
}

namespace UE::InteractiveVisualizers::Entity
{

struct FComponentIconVisualizerParams
{
	/** UTexture2D, loaded synchronously. */
	FSoftObjectPath IconPath;

	FLinearColor Color = FLinearColor::White;

	float WorldSize = 32.0f;
};

/** Makes a visualizer drawing an editor sprite-like icon at the component's entity. Clicking it selects the entity. */
ENTITYINTERACTIVEVISUALIZERS_API TSharedRef<UE::InteractiveVisualizers::IVisualizer> MakeComponentIconVisualizer(
	UE::Editor::DataStorage::RowHandle Row, const FComponentIconVisualizerParams& Params);

} // namespace UE::InteractiveVisualizers::Entity
