// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "VisualizerInterfaces.h"

class FCanvas;
class FPrimitiveDrawInterface;
class IToolsContextRenderAPI;

namespace verse
{
	class light_component;
}

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Shared base for the dedicated verse light-component visualizers
 */
class FLightComponentVisualizerBase : public UE::InteractiveVisualizers::IVisualizer
{
public:
	explicit FLightComponentVisualizerBase(UE::Editor::DataStorage::RowHandle InRow);

	//~ Begin IVisualizer Interface
	virtual void Render(IToolsContextRenderAPI* RenderAPI) const override final;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) const override {}
	virtual FTransform GetTargetLocalToWorld() const override final;
	virtual UE::Geometry::FAxisAlignedBox3d GetTargetBounds() const override final;
	//~ End IVisualizer Interface

protected:
	verse::light_component* ResolveLightComponent() const;

	static FTransform GetWorldTransformNoScale(const verse::light_component& Light);

	/* Draw helpers */
	static void DrawAttenuationSphere(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, double AttenuationRadius);
	static void DrawSourceCapsule(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, double SourceRadius, double SourceLength);

	virtual void DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const = 0;

	virtual double GetBoundingRadius(verse::light_component& Light) const { return 0.0; }

	/* TEDS row that holds the light component */
	const UE::Editor::DataStorage::RowHandle Row;
};

/** verse::spot_light_component */
class FSpotLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;
};

/** verse::sphere_light_component */
class FSphereLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;
};

/** verse::capsule_light_component */
class FCapsuleLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;
};

/** verse::rect_light_component */
class FRectLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;
};

/** verse::directional_light_component */
class FDirectionalLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;
};

} // namespace UE::InteractiveVisualizers::Entity
