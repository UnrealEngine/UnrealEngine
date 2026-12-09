// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "VisualizerInterfaces.h"

class FCanvas;
class IToolsContextRenderAPI;

namespace verse
{
	class decal_component;
}

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Dedicated ITF visualizer for verse::decal_component (draw-only)
 */
class FDecalComponentVisualizer final : public UE::InteractiveVisualizers::IVisualizer
{
public:
	explicit FDecalComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow);

	//~ Begin IVisualizer Interface
	virtual void Render(IToolsContextRenderAPI* RenderAPI) const override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) const override {}
	virtual FTransform GetTargetLocalToWorld() const override;
	virtual UE::Geometry::FAxisAlignedBox3d GetTargetBounds() const override;
	//~ End IVisualizer Interface

private:
	verse::decal_component* ResolveDecalComponent() const;

	// World transform from the verse component's entity/transform. Keeps scale (the projection box scales).
	static FTransform GetWorldTransform(const verse::decal_component& Decal);

	// Projection box extent. Sourced from the proxy UDecalComponent - verse::decal_component has no size accessor.
	static FVector GetDecalSize(const verse::decal_component& Decal);

	/* TEDS row that holds the decal component */
	const UE::Editor::DataStorage::RowHandle Row;
};

} // namespace UE::InteractiveVisualizers::Entity