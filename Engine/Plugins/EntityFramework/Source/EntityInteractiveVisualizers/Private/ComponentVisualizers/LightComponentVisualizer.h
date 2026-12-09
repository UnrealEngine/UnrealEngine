// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "VisualizerHandleSet.h"
#include "VisualizerInterfaces.h"

class FCanvas;
class FPrimitiveDrawInterface;
class IToolsContextRenderAPI;

namespace verse
{
	class capsule_light_component;
	class light_component;
	class rect_light_component;
	class sphere_light_component;
	class spot_light_component;
}

namespace UE::InteractiveVisualizers::Entity
{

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

	static void DrawAttenuationSphere(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, double AttenuationRadius);
	static void DrawSourceCapsule(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, double SourceRadius, double SourceLength);

	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const = 0;

	virtual double GetBoundingRadius(verse::light_component& Light) const { return 0.0; }

	/** Local lights follow the Light Radius show flag, as the legacy point, spot and rect light visualizers do. */
	virtual bool IsHiddenByLightRadiusShowFlag() const { return true; }

	/** Whether the editor viewport receiving input (hovered, else active) draws the light. */
	bool IsDrawnInActiveViewport() const;

	const UE::Editor::DataStorage::RowHandle Row;
};

/** Global Light Manipulators activation flag */
bool AreLightManipulatorsEnabled();

/** Light with manipulators. Lights are opt-in on top of the global toggle. */
template <typename HandleIdType>
class TLightManipulatorVisualizer : public FLightComponentVisualizerBase
{
public:
	using FHandleEntry = UE::InteractiveVisualizers::TVisualizerHandleEntry<HandleIdType>;
	using FHandleEntries = UE::InteractiveVisualizers::TVisualizerHandleEntries<HandleIdType>;

	UE_NONCOPYABLE(TLightManipulatorVisualizer);

	explicit TLightManipulatorVisualizer(UE::Editor::DataStorage::RowHandle InRow)
		: FLightComponentVisualizerBase(InRow)
		, Handles(*this, [this](FHandleEntries& OutEntries) { DescribeHandles(OutEntries); })
	{
		// Hit tests see no show flags, so handles hidden in every viewport must not stay pickable.
		Handles.SetEnabledGate([this]() { return AreLightManipulatorsEnabled() && IsDrawnInActiveViewport(); });
	}

	//~ Begin IVisualizer Interface
	virtual UE::InteractiveVisualizers::ISelector* GetSelector() override
	{
		if (!Handles.AreManipulatorsEnabled())
		{
			Handles.Clear();
			return nullptr;
		}

		return &Handles;
	}
	//~ End IVisualizer Interface

protected:
	virtual void DescribeHandles(FHandleEntries& OutEntries) const = 0;

	UE::InteractiveVisualizers::TVisualizerHandleSet<HandleIdType> Handles;
};

enum class ESpotLightHandleKind : uint8
{
	OuterCone,
	InnerCone,
	AttenuationRadius,
	CastShadows
};

/** verse::spot_light_component */
class FSpotLightComponentVisualizer final : public TLightManipulatorVisualizer<UE::InteractiveVisualizers::TIndexedHandleId<ESpotLightHandleKind>>
{
public:
	explicit FSpotLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow);

protected:
	virtual void DescribeHandles(FHandleEntries& OutEntries) const override;
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	verse::spot_light_component* ResolveSpotLightComponent() const;

	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef AttenuationRadiusProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef OuterConeAngleProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef InnerConeAngleProperty;
	const UE::InteractiveVisualizers::FVisualizerFlagPropertyRef CastShadowsProperty;
};

enum class ESphereLightHandle : uint8
{
	AttenuationRadius,
	SourceRadius
};

/** verse::sphere_light_component */
class FSphereLightComponentVisualizer final : public TLightManipulatorVisualizer<ESphereLightHandle>
{
public:
	explicit FSphereLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow);

protected:
	virtual void DescribeHandles(FHandleEntries& OutEntries) const override;
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	verse::sphere_light_component* ResolveSphereLightComponent() const;

	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef AttenuationRadiusProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef SourceRadiusProperty;
};

enum class ECapsuleLightHandle : uint8
{
	AttenuationRadius,
	SourceRadius,
	SourceLength
};

/** verse::capsule_light_component */
class FCapsuleLightComponentVisualizer final : public TLightManipulatorVisualizer<ECapsuleLightHandle>
{
public:
	explicit FCapsuleLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow);

protected:
	virtual void DescribeHandles(FHandleEntries& OutEntries) const override;
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	verse::capsule_light_component* ResolveCapsuleLightComponent() const;

	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef AttenuationRadiusProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef SourceRadiusProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef SourceLengthProperty;
};

enum class ERectLightHandle : uint8
{
	AttenuationRadius,
	SourceWidth,
	SourceHeight,
	BarnDoorLength,
	BarnDoorAngle
};

/** verse::rect_light_component */
class FRectLightComponentVisualizer final : public TLightManipulatorVisualizer<ERectLightHandle>
{
public:
	explicit FRectLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow);

protected:
	virtual void DescribeHandles(FHandleEntries& OutEntries) const override;
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	verse::rect_light_component* ResolveRectLightComponent() const;

	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef AttenuationRadiusProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef SourceWidthProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef SourceHeightProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef BarnDoorLengthProperty;
	const UE::InteractiveVisualizers::FVisualizerScalarPropertyRef BarnDoorAngleProperty;
};

/** verse::directional_light_component */
class FDirectionalLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

	/** Has no radius to show, and no legacy visualizer whose show flag it would mirror. */
	virtual bool IsHiddenByLightRadiusShowFlag() const override { return false; }
};

} // namespace UE::InteractiveVisualizers::Entity
