// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "VisualizerHandles.h"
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

enum class ESpotLightManipulatorHandle
{
	OuterCone_1,
	OuterCone_2,
	InnerCone_1,
	InnerCone_2,
	AttenuationRadius,
	CastShadows
};

enum class ESphereLightManipulatorHandle
{
	AttenuationRadius,
	SourceRadius
};

enum class ECapsuleLightManipulatorHandle
{
	AttenuationRadius,
	SourceRadius,
	SourceLength
};

enum class ERectLightManipulatorHandle
{
	AttenuationRadius,
	SourceWidth,
	SourceHeight,
	BarnDoorLength,
	BarnDoorAngle
};

/** Travel a handle has left along a circle. Angles are measured from AxisULocal towards AxisVLocal. */
struct FLightManipulatorGuideArc
{
	FVector CenterLocal = FVector::ZeroVector;

	FVector AxisULocal = FVector::XAxisVector;
	FVector AxisVLocal = FVector::YAxisVector;

	double Radius = 0.0;
	double MinAngleDegrees = 0.0;
	double MaxAngleDegrees = 0.0;
};

/** Travel a handle has left along a straight run. */
struct FLightManipulatorGuideLine
{
	FVector StartLocal = FVector::ZeroVector;
	FVector EndLocal = FVector::ZeroVector;
};

struct FLightManipulatorHandleDesc
{
	UE::InteractiveVisualizers::FVisualizerHandle Placement;

	//At most one guide is ever set
	TOptional<FLightManipulatorGuideArc> GuideArc;
	TOptional<FLightManipulatorGuideLine> GuideLine;
};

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

	const UE::Editor::DataStorage::RowHandle Row;
};

/** Global Light Manipulators activation flag */
bool AreLightManipulatorsEnabled();

void DrawLightManipulatorGuide(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, const FLightManipulatorHandleDesc& Desc);

/** Base light manipulator class */
template <typename HandleIdType>
class TLightManipulatorVisualizer
	: public FLightComponentVisualizerBase
	, public UE::InteractiveVisualizers::TVisualizerHandleSelector<HandleIdType>
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;
	using FHandleSelector = UE::InteractiveVisualizers::TVisualizerHandleSelector<HandleIdType>;

	//~ Begin IVisualizer Interface
	virtual UE::InteractiveVisualizers::ISelector* GetSelector() override
	{
		if (!AreLightManipulatorsEnabled())
		{
			this->Clear();
			return nullptr;
		}

		return this;
	}
	//~ End IVisualizer Interface

protected:
	//~ Begin TVisualizerHandleSelector Interface
	virtual TOptional<UE::InteractiveVisualizers::FVisualizerHandle> GetHandlePlacement(HandleIdType Handle) const override
	{
		if (const TOptional<FLightManipulatorHandleDesc> Desc = DescribeHandle(Handle); Desc.IsSet())
		{
			return Desc->Placement;
		}

		return {};
	}

	virtual FTransform GetHandleToWorld() const override { return GetTargetLocalToWorld(); }
	//~ End TVisualizerHandleSelector Interface

	/** Sole authority: drawing, picking and transform targets all read this. Unset once the light has gone. */
	virtual TOptional<FLightManipulatorHandleDesc> DescribeHandle(HandleIdType Handle) const = 0;

	/** Main Draw manipulator function. Draw guides first, then draw handles */
	void DrawManipulators(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld) const
	{
		if (!AreLightManipulatorsEnabled())
		{
			return;
		}

		for (const HandleIdType Handle : this->GetHandleIds())
		{
			if (!this->IsHandleEngaged(Handle))
			{
				continue;
			}

			if (const TOptional<FLightManipulatorHandleDesc> Desc = DescribeHandle(Handle); Desc.IsSet())
			{
				DrawLightManipulatorGuide(PDI, LightToWorld, Desc.GetValue());
			}
		}

		this->DrawHandles(PDI, RenderAPI);
	}
};

/** verse::spot_light_component */
class FSpotLightComponentVisualizer final : public TLightManipulatorVisualizer<ESpotLightManipulatorHandle>
{
public:
	using TLightManipulatorVisualizer::TLightManipulatorVisualizer;

	using EManipulatorHandle = ESpotLightManipulatorHandle;

protected:
	//~ Begin TVisualizerHandleSelector Interface
	virtual TArrayView<const EManipulatorHandle> GetHandleIds() const override { return AllHandles; }
	virtual TSharedPtr<UE::InteractiveVisualizers::ITransformer> MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const override;
	virtual EManipulatorHandle GetHandleGroupKey(EManipulatorHandle Handle) const override;
	virtual EHandleActionType ActionHandleType(EManipulatorHandle Handle) const override;
	virtual void OnActionHandleClicked(EManipulatorHandle Handle) override;
	virtual UE::InteractiveVisualizers::FVisualizerHandleStyle GetHandleStyle(EManipulatorHandle Handle, UE::InteractiveVisualizers::EVisualizerHandleState State) const override;
	virtual TOptional<FText> GetHandleToolTipText(EManipulatorHandle Handle) const override;
	virtual void DrawHandle(
		FPrimitiveDrawInterface& PDI,
		IToolsContextRenderAPI& RenderAPI,
		const FTransform& HandleToWorld,
		EManipulatorHandle Handle,
		const UE::InteractiveVisualizers::FVisualizerHandle& Placement,
		UE::InteractiveVisualizers::EVisualizerHandleState State) const override;
	//~ End TVisualizerHandleSelector Interface

	virtual TOptional<FLightManipulatorHandleDesc> DescribeHandle(EManipulatorHandle Handle) const override;

	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	static constexpr EManipulatorHandle AllHandles[] =
	{
		EManipulatorHandle::OuterCone_1,
		EManipulatorHandle::OuterCone_2,
		EManipulatorHandle::InnerCone_1,
		EManipulatorHandle::InnerCone_2,
		EManipulatorHandle::AttenuationRadius,
		EManipulatorHandle::CastShadows
	};

	static double GetHandleSign(EManipulatorHandle Handle);

	verse::spot_light_component* ResolveSpotLightComponent() const;
};

/** verse::sphere_light_component */
class FSphereLightComponentVisualizer final : public TLightManipulatorVisualizer<ESphereLightManipulatorHandle>
{
public:
	using TLightManipulatorVisualizer::TLightManipulatorVisualizer;

	using EManipulatorHandle = ESphereLightManipulatorHandle;

protected:
	//~ Begin TVisualizerHandleSelector Interface
	virtual TArrayView<const EManipulatorHandle> GetHandleIds() const override { return AllHandles; }
	virtual TSharedPtr<UE::InteractiveVisualizers::ITransformer> MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const override;
	virtual TOptional<FText> GetHandleToolTipText(EManipulatorHandle Handle) const override;
	//~ End TVisualizerHandleSelector Interface

	virtual TOptional<FLightManipulatorHandleDesc> DescribeHandle(EManipulatorHandle Handle) const override;

	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	static constexpr EManipulatorHandle AllHandles[] =
	{
		EManipulatorHandle::AttenuationRadius,
		EManipulatorHandle::SourceRadius
	};

	verse::sphere_light_component* ResolveSphereLightComponent() const;
};

/** verse::capsule_light_component */
class FCapsuleLightComponentVisualizer final : public TLightManipulatorVisualizer<ECapsuleLightManipulatorHandle>
{
public:
	using TLightManipulatorVisualizer::TLightManipulatorVisualizer;

	using EManipulatorHandle = ECapsuleLightManipulatorHandle;

protected:
	//~ Begin TVisualizerHandleSelector Interface
	virtual TArrayView<const EManipulatorHandle> GetHandleIds() const override { return AllHandles; }
	virtual TSharedPtr<UE::InteractiveVisualizers::ITransformer> MakeHandleTransformer(EManipulatorHandle Handle,
		const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const override;
	virtual TOptional<FText> GetHandleToolTipText(EManipulatorHandle Handle) const override;
	//~ End TVisualizerHandleSelector Interface

	virtual TOptional<FLightManipulatorHandleDesc> DescribeHandle(EManipulatorHandle Handle) const override;

	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	static constexpr EManipulatorHandle AllHandles[] =
	{
		EManipulatorHandle::AttenuationRadius,
		EManipulatorHandle::SourceRadius,
		EManipulatorHandle::SourceLength
	};

	verse::capsule_light_component* ResolveCapsuleLightComponent() const;
};

/** verse::rect_light_component */
class FRectLightComponentVisualizer final : public TLightManipulatorVisualizer<ERectLightManipulatorHandle>
{
public:
	using TLightManipulatorVisualizer::TLightManipulatorVisualizer;

	using EManipulatorHandle = ERectLightManipulatorHandle;

protected:
	//~ Begin TVisualizerHandleSelector Interface
	virtual TArrayView<const EManipulatorHandle> GetHandleIds() const override { return AllHandles; }
	virtual TSharedPtr<UE::InteractiveVisualizers::ITransformer> MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const override;
	virtual TOptional<FText> GetHandleToolTipText(EManipulatorHandle Handle) const override;
	//~ End TVisualizerHandleSelector Interface

	virtual TOptional<FLightManipulatorHandleDesc> DescribeHandle(EManipulatorHandle Handle) const override;

	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;

private:
	static constexpr EManipulatorHandle AllHandles[] =
	{
		EManipulatorHandle::AttenuationRadius,
		EManipulatorHandle::SourceWidth,
		EManipulatorHandle::SourceHeight,
		EManipulatorHandle::BarnDoorLength,
		EManipulatorHandle::BarnDoorAngle
	};

	verse::rect_light_component* ResolveRectLightComponent() const;
};

/** verse::directional_light_component */
class FDirectionalLightComponentVisualizer final : public FLightComponentVisualizerBase
{
public:
	using FLightComponentVisualizerBase::FLightComponentVisualizerBase;

protected:
	virtual void DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const override;
	virtual double GetBoundingRadius(verse::light_component& Light) const override;
};

} // namespace UE::InteractiveVisualizers::Entity
