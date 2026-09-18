// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/LightComponentVisualizer.h"

#include "CapsuleLightEntityComponent.h"
#include "ComponentVisualizers/LightTransformers.h"
#include "ComponentVisualizers/VersePropertyAccessors.h"
#include "Components/RectLightComponent.h"
#include "HAL/IConsoleManager.h"
#include "DirectionalLightEntityComponent.h"
#include "LightEntityComponent.h"
#include "Math/Axis.h"
#include "Math/Box.h"
#include "PrimitiveDrawingUtils.h"
#include "RectLightEntityComponent.h"
#include "SceneManagement.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"
#include "ToolContextInterfaces.h"
#include "TransformEntityComponent.h"
#include "UnrealClient.h"
#include "VisualizerRowUtils.h"

#define LOCTEXT_NAMESPACE "LightComponentVisualizer"

namespace UE::InteractiveVisualizers::Entity
{

namespace LightComponentVisualizerLocals
{
	bool bEnableLightManipulators = false;
	FAutoConsoleVariableRef CVarEnableLightManipulators(
		TEXT("Editor.ITFVisualizer.EnableLightManipulators"),
		bEnableLightManipulators,
		TEXT("If true, ITF light visualizers offer draggable handles for their properties.\n")
	);

	// Rendering constants. Match legacy visualizer values
	constexpr int32 ConeSides = 32;
	constexpr int32 ArcFrequency = 8;
	constexpr int32 CapSegments = 10;
	constexpr int32 CapsuleSides = 25;

	constexpr FColor AttenuationColor(200, 255, 255);
	constexpr FColor SourceColor(231, 239, 0, 255);
	constexpr FColor OuterConeColor(200, 255, 255);
	constexpr FColor InnerConeColor(150, 200, 255);
	constexpr FColor DirectionalArrowColor(200, 255, 255);

	constexpr float DirectionalArrowLength = 200.0f;
	constexpr float DirectionalArrowSize = 20.0f;

	// Fixed rather than scaled by the attenuation radius, so the toggle stays the same object to click.
	constexpr float CastShadowsArrowLength = 200.0f;
	constexpr float CastShadowsArrowSize = 20.0f;

	constexpr FColor CastShadowsEnabledColor(255, 220, 130);
	constexpr FColor CastShadowsDisabledColor(110, 110, 110);

	// Fractions of the distance the handle sits at, so guides scale with whatever shape they belong to.
	constexpr double HandleTrajectoryDashScale = 0.03;

	constexpr double HandleTrajectoryOvershootScale = 0.25;

	template <typename TLight>
	double GetAttenuationRadiusOrDefault(TLight& Light)
	{
		return Light.GetAttenuationRadius(Eaccessor{}).Get(DefaultAttenuationRadius);
	}

	const FVerseBoolAccessor& GetCastShadowsAccessor()
	{
		// The storage field, not the accessor-backed alias that shares its display name.
		static const FVerseBoolAccessor Property(TEXT("_CastShadows"));
		return Property;
	}

	bool DoesCastShadows(const verse::light_component& Light)
	{
		return GetCastShadowsAccessor().Read(Light).Get(true);
	}

	/** Every arc here sweeps from the light's forward axis, so only the radial direction varies. */
	FLightManipulatorGuideArc MakeGuideArc(const FVector& CenterLocal, const FVector& OutwardAxisLocal, double Radius, double MinAngleDegrees, double MaxAngleDegrees)
	{
		return FLightManipulatorGuideArc
		{
			.CenterLocal = CenterLocal,
			.AxisULocal = FVector::XAxisVector,
			.AxisVLocal = OutwardAxisLocal,
			.Radius = Radius,
			.MinAngleDegrees = MinAngleDegrees,
			.MaxAngleDegrees = MaxAngleDegrees
		};
	}

	/** Runs past the handle by a fixed fraction, so there is always visible travel to aim at. */
	FLightManipulatorGuideLine MakeGuideLine(const FVector& StartLocal, const FVector& HandleLocal)
	{
		return FLightManipulatorGuideLine
		{
			.StartLocal = StartLocal,
			.EndLocal = StartLocal + (1.0 + HandleTrajectoryOvershootScale) * (HandleLocal - StartLocal)
		};
	}

	/** Every local light declares an attenuation radius and places its handle the same way. */
	FLightManipulatorHandleDesc DescribeAttenuationRadiusHandle(double AttenuationRadius)
	{
		const FVector LocalPosition = GetAttenuationRadiusHandleLocal(AttenuationRadius);

		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = LocalPosition,
				.OutwardAxisLocal = FVector::XAxisVector
			},
			.GuideLine = MakeGuideLine(FVector::ZeroVector, LocalPosition)
		};
	}

	/**
	 * The angle the flap is actually drawn at. Past the renderer's clamp the flap stops opening, so a handle
	 * placed on the authored angle would drift off the geometry it belongs to.
	 */
	double GetDrawnBarnDoorAngleDegrees(verse::rect_light_component& Rect)
	{
		return FMath::Clamp<double>(Rect.GetBarnDoorAngleDegrees(Eaccessor{}), MinBarnDoorAngleDegrees, GetRectLightBarnDoorMaxAngle());
	}

	/** One decimal: whole units look stuck on a slow drag, full precision is unreadable. */
	FText FormatHandleValue(double Value)
	{
		FNumberFormattingOptions Options;
		Options.MinimumFractionalDigits = 1;
		Options.MaximumFractionalDigits = 1;

		return FText::AsNumber(Value, &Options);
	}

	/** Every local light declares one, under the same name. */
	FText MakeAttenuationRadiusToolTip(double AttenuationRadius)
	{
		return FText::Format(LOCTEXT("AttenuationRadiusToolTip", "Attenuation Radius: {0}"), FormatHandleValue(AttenuationRadius));
	}

	/** A source dimension measured outwards from the light's origin along one axis. */
	FLightManipulatorHandleDesc DescribeSourceHandle(double Offset, const FVector& OutwardAxisLocal)
	{
		const FVector LocalPosition = GetSourceHandleLocal(Offset, OutwardAxisLocal);

		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = LocalPosition,
				.OutwardAxisLocal = OutwardAxisLocal
			},
			.GuideLine = MakeGuideLine(FVector::ZeroVector, LocalPosition)
		};
	}
}

FLightComponentVisualizerBase::FLightComponentVisualizerBase(UE::Editor::DataStorage::RowHandle InRow)
	: Row(InRow)
{
}

verse::light_component* FLightComponentVisualizerBase::ResolveLightComponent() const
{
	return UE::InteractiveVisualizers::ResolveObjectFromRow<verse::light_component>(Row);
}

FTransform FLightComponentVisualizerBase::GetWorldTransformNoScale(const verse::light_component& Light)
{
	if (const verse::entity* Entity = Light.GetEntity())
	{
		if (const verse::transform_component* TransformComponent = UE::SceneGraphAPI::GetRelevantTransformComponent(Entity))
		{
			FTransform TransformNoScale = TransformComponent->GetGlobalFTransform();
			TransformNoScale.RemoveScaling();
			return TransformNoScale;
		}
	}
	return FTransform::Identity;
}

void FLightComponentVisualizerBase::DrawAttenuationSphere(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, double AttenuationRadius)
{
	using namespace LightComponentVisualizerLocals;

	DrawWireSphereAutoSides(&PDI, LightToWorld, AttenuationColor, AttenuationRadius, SDPG_World);
}

void FLightComponentVisualizerBase::DrawSourceCapsule(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, double SourceRadius, double SourceLength)
{
	using namespace LightComponentVisualizerLocals;

	DrawWireCapsule(
		&PDI,
		LightToWorld.GetTranslation(),
		LightToWorld.GetUnitAxis(EAxis::X),
		LightToWorld.GetUnitAxis(EAxis::Y),
		LightToWorld.GetUnitAxis(EAxis::Z),
		SourceColor,
		SourceRadius,
		0.5 * SourceLength + SourceRadius,
		CapsuleSides,
		SDPG_World);
}

void FLightComponentVisualizerBase::Render(IToolsContextRenderAPI* RenderAPI) const
{
	verse::light_component* Light = ResolveLightComponent();
	if (Light == nullptr || RenderAPI == nullptr)
	{
		return;
	}

	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	if (PDI == nullptr)
	{
		return;
	}

	DrawLight(*PDI, *RenderAPI, GetWorldTransformNoScale(*Light), *Light);
}

FTransform FLightComponentVisualizerBase::GetTargetLocalToWorld() const
{
	if (const verse::light_component* Light = ResolveLightComponent())
	{
		return GetWorldTransformNoScale(*Light);
	}

	return FTransform::Identity;
}

UE::Geometry::FAxisAlignedBox3d FLightComponentVisualizerBase::GetTargetBounds() const
{
	// Local-space bounds enclosing the light's extent. Only consumed by transform/pivot code, which is inactive for a light that provides no ISelector.
	if (verse::light_component* Light = ResolveLightComponent())
	{
		const double Radius = GetBoundingRadius(*Light);
		if (Radius > 0.0)
		{
			return UE::Geometry::FAxisAlignedBox3d(FVector3d(-Radius, -Radius, -Radius), FVector3d(Radius, Radius, Radius));
		}
	}

	return UE::Geometry::FAxisAlignedBox3d::Empty();
}

bool AreLightManipulatorsEnabled()
{
	return LightComponentVisualizerLocals::bEnableLightManipulators;
}

void DrawLightManipulatorGuide(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, const FLightManipulatorHandleDesc& Desc)
{
	using namespace LightComponentVisualizerLocals;

	if (Desc.GuideArc.IsSet())
	{
		const FLightManipulatorGuideArc& Arc = Desc.GuideArc.GetValue();
		const double DashLength = HandleTrajectoryDashScale * Arc.Radius;

		if (DashLength > 0.0)
		{
			DrawDashedArc(
				PDI,
				LightToWorld.TransformPosition(Arc.CenterLocal),
				LightToWorld.TransformVectorNoScale(Arc.AxisULocal),
				LightToWorld.TransformVectorNoScale(Arc.AxisVLocal),
				Arc.Radius,
				FMath::DegreesToRadians(Arc.MinAngleDegrees),
				FMath::DegreesToRadians(Arc.MaxAngleDegrees),
				VisualizerHandleGuideColor,
				DashLength,
				SDPG_Foreground);
		}
	}
	else if (Desc.GuideLine.IsSet())
	{
		const FLightManipulatorGuideLine& Line = Desc.GuideLine.GetValue();

		// Sized from where the handle sits rather than the whole run, so the overshoot cannot change dash density.
		const double DashLength = HandleTrajectoryDashScale * FVector::Dist(Desc.Placement.LocalPosition, Line.StartLocal);

		if (DashLength > 0.0)
		{
			DrawDashedLine(
				&PDI,
				LightToWorld.TransformPosition(Line.StartLocal),
				LightToWorld.TransformPosition(Line.EndLocal),
				VisualizerHandleGuideColor,
				DashLength,
				SDPG_Foreground);
		}
	}
}

//////////////////////////////////////////////////////////////////////////
// Spot
void FSpotLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::spot_light_component* Spot = Cast<verse::spot_light_component>(&Light);
	if (Spot == nullptr)
	{
		return;
	}

	const double AttenuationRadius = GetAttenuationRadiusOrDefault(*Spot);

	DrawWireSphereCappedCone(
		&PDI,
		LightToWorld,
		AttenuationRadius,
		Spot->GetOuterConeAngleDegrees(Eaccessor{}),
		ConeSides,
		ArcFrequency,
		CapSegments,
		OuterConeColor,
		SDPG_World);
	DrawWireSphereCappedCone(
		&PDI,
		LightToWorld,
		AttenuationRadius,
		Spot->GetInnerConeAngleDegrees(Eaccessor{}),
		ConeSides,
		ArcFrequency,
		CapSegments,
		InnerConeColor,
		SDPG_World);

	DrawManipulators(PDI, RenderAPI, LightToWorld);
}

double FSpotLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::spot_light_component* Spot = Cast<verse::spot_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Spot);
	}

	return 0.0;
}

verse::spot_light_component* FSpotLightComponentVisualizer::ResolveSpotLightComponent() const
{
	return UE::InteractiveVisualizers::ResolveObjectFromRow<verse::spot_light_component>(Row);
}

double FSpotLightComponentVisualizer::GetHandleSign(EManipulatorHandle Handle)
{
	return (Handle == EManipulatorHandle::OuterCone_2 || Handle == EManipulatorHandle::InnerCone_2) ? -1.0 : 1.0;
}

FSpotLightComponentVisualizer::EManipulatorHandle FSpotLightComponentVisualizer::GetHandleGroupKey(EManipulatorHandle Handle) const
{
	switch (Handle)
	{
	case EManipulatorHandle::OuterCone_2:
		return EManipulatorHandle::OuterCone_1;

	case EManipulatorHandle::InnerCone_2:
		return EManipulatorHandle::InnerCone_1;

	default:
		// Naming only the followers, because a handle added later stands alone until it is given a group.
		return Handle;
	}
}

TLightManipulatorVisualizer<ESpotLightManipulatorHandle>::EHandleActionType FSpotLightComponentVisualizer::ActionHandleType(EManipulatorHandle Handle) const
{
	return (Handle == EManipulatorHandle::CastShadows) ? EHandleActionType::Click : EHandleActionType::Drag;
}

void FSpotLightComponentVisualizer::OnActionHandleClicked(EManipulatorHandle Handle)
{
	using namespace LightComponentVisualizerLocals;

	if (Handle != EManipulatorHandle::CastShadows)
	{
		return;
	}

	verse::spot_light_component* Spot = ResolveSpotLightComponent();
	if (Spot == nullptr)
	{
		return;
	}

	SetVersePropertyTransacted(*Spot, GetCastShadowsAccessor(), !DoesCastShadows(*Spot),
		LOCTEXT("ToggleCastShadows", "Toggle Cast Shadows"));
}

UE::InteractiveVisualizers::FVisualizerHandleStyle FSpotLightComponentVisualizer::GetHandleStyle(EManipulatorHandle Handle, UE::InteractiveVisualizers::EVisualizerHandleState State) const
{
	using namespace LightComponentVisualizerLocals;

	UE::InteractiveVisualizers::FVisualizerHandleStyle Style =
		UE::InteractiveVisualizers::GetVisualizerHandleStyle(State);

	verse::spot_light_component* Spot = ResolveSpotLightComponent();

	// Hover and selection feedback stays on the shared palette so every handle reads the same way.
	if (Handle == EManipulatorHandle::CastShadows
		&& State == UE::InteractiveVisualizers::EVisualizerHandleState::Normal
		&& Spot != nullptr)
	{
		Style.Color = DoesCastShadows(*Spot) ? CastShadowsEnabledColor : CastShadowsDisabledColor;
	}

	return Style;
}

TOptional<FText> FSpotLightComponentVisualizer::GetHandleToolTipText(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::spot_light_component* Spot = ResolveSpotLightComponent();
	if (Spot == nullptr)
	{
		return {};
	}

	// Read live, not from DescribeHandle: the caption reports the property, not where the handle sits.
	switch (Handle)
	{
	case EManipulatorHandle::OuterCone_1:
	case EManipulatorHandle::OuterCone_2:
		return FText::Format(
			LOCTEXT("OuterConeAngleToolTip", "Outer Cone Angle: {0}\u00B0"),
			FormatHandleValue(Spot->GetOuterConeAngleDegrees(Eaccessor{})));

	case EManipulatorHandle::InnerCone_1:
	case EManipulatorHandle::InnerCone_2:
		return FText::Format(
			LOCTEXT("InnerConeAngleToolTip", "Inner Cone Angle: {0}\u00B0"),
			FormatHandleValue(Spot->GetInnerConeAngleDegrees(Eaccessor{})));

	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusToolTip(GetAttenuationRadiusOrDefault(*Spot));

	case EManipulatorHandle::CastShadows:
		// The action, not the state: the arrow already carries the state in its color.
		return DoesCastShadows(*Spot)
			? LOCTEXT("DisableCastShadowsToolTip", "Disable Cast Shadows")
			: LOCTEXT("EnableCastShadowsToolTip", "Enable Cast Shadows");
	}

	checkNoEntry();
	return {};
}

void FSpotLightComponentVisualizer::DrawHandle(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FTransform& HandleToWorld,
	EManipulatorHandle Handle,
	const UE::InteractiveVisualizers::FVisualizerHandle& Placement,
	UE::InteractiveVisualizers::EVisualizerHandleState State) const
{
	using namespace LightComponentVisualizerLocals;

	if (Handle != EManipulatorHandle::CastShadows)
	{
		FHandleSelector::DrawHandle(PDI, RenderAPI, HandleToWorld, Handle, Placement, State);
		return;
	}

	// The arrow is the whole handle, so it carries its own state color rather than sitting under a glyph.
	const FTransform ArrowToWorld = FTransform(Placement.LocalPosition) * HandleToWorld;

	DrawDirectionalArrow(
		&PDI,
		ArrowToWorld.ToMatrixNoScale(),
		GetHandleStyle(Handle, State).Color,
		CastShadowsArrowLength,
		CastShadowsArrowSize,
		SDPG_Foreground);
}

TOptional<FLightManipulatorHandleDesc> FSpotLightComponentVisualizer::DescribeHandle(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::spot_light_component* Spot = ResolveSpotLightComponent();
	if (Spot == nullptr)
	{
		return {};
	}

	const double AttenuationRadius = GetAttenuationRadiusOrDefault(*Spot);

	switch (Handle)
	{
	case EManipulatorHandle::OuterCone_1:
	case EManipulatorHandle::OuterCone_2:
	{
		const double ConeAngleDegrees = Spot->GetOuterConeAngleDegrees(Eaccessor{});
		const FVector OutwardAxisLocal = GetHandleSign(Handle) * FVector::YAxisVector;

		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = GetConeHandleLocal(ConeAngleDegrees, AttenuationRadius, OutwardAxisLocal),
				.OutwardAxisLocal = OutwardAxisLocal
			},
			.GuideArc = MakeGuideArc(FVector::ZeroVector, OutwardAxisLocal, AttenuationRadius, ConeAngleDegrees, MaxOuterConeAngleDegrees)
		};
	}

	case EManipulatorHandle::InnerCone_1:
	case EManipulatorHandle::InnerCone_2:
	{
		// Perpendicular to the outer pair's diameter, so the two pairs never overlap.
		const double ConeAngleDegrees = Spot->GetInnerConeAngleDegrees(Eaccessor{});
		const FVector OutwardAxisLocal = GetHandleSign(Handle) * FVector::ZAxisVector;

		// The guide stops at the outer cone angle, which is where the drag actually stops.
		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = GetConeHandleLocal(ConeAngleDegrees, AttenuationRadius, OutwardAxisLocal),
				.OutwardAxisLocal = OutwardAxisLocal
			},
			.GuideArc = MakeGuideArc(FVector::ZeroVector, OutwardAxisLocal, AttenuationRadius, ConeAngleDegrees, GetMaxDraggableInnerConeAngleDegrees(*Spot))
		};
	}

	case EManipulatorHandle::AttenuationRadius:
		return DescribeAttenuationRadiusHandle(AttenuationRadius);

	case EManipulatorHandle::CastShadows:
	{
		// Shares its start with the attenuation handle, which keeps that point because a point beats a segment.
		const FVector StartLocal = GetAttenuationRadiusHandleLocal(AttenuationRadius);

		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = StartLocal,
				.OutwardAxisLocal = FVector::XAxisVector,
				.LocalEndPosition = StartLocal + CastShadowsArrowLength * FVector::XAxisVector
			}
		};
	}
	}

	checkNoEntry();
	return {};
}

TSharedPtr<UE::InteractiveVisualizers::ITransformer> FSpotLightComponentVisualizer::MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const
{
	verse::spot_light_component* Spot = ResolveSpotLightComponent();
	if (Spot == nullptr)
	{
		return {};
	}

	// Captured here rather than per frame, so the attenuation radius cannot shift mid-drag.
	const double ConeRadius = LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Spot);

	// The outward axis carries the grabbed handle's sign, so transformers need no handle identity.
	switch (Handle)
	{
	case EManipulatorHandle::OuterCone_1:
	case EManipulatorHandle::OuterCone_2:
		return MakeOuterConeAngleTransformer(Row, ConeRadius, Placement.OutwardAxisLocal);

	case EManipulatorHandle::InnerCone_1:
	case EManipulatorHandle::InnerCone_2:
		return MakeInnerConeAngleTransformer(Row, ConeRadius, Placement.OutwardAxisLocal);

	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusTransformer(Row);

	case EManipulatorHandle::CastShadows:
		// Action handles are never selected, so this is unreachable for them.
		return {};
	}

	checkNoEntry();
	return {};
}

//////////////////////////////////////////////////////////////////////////
// Sphere
void FSphereLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::sphere_light_component* Sphere = Cast<verse::sphere_light_component>(&Light);
	if (Sphere == nullptr)
	{
		return;
	}

	DrawAttenuationSphere(PDI, LightToWorld, GetAttenuationRadiusOrDefault(*Sphere));
	DrawSourceCapsule(PDI, LightToWorld, Sphere->GetSourceRadius(Eaccessor{}), /*SourceLength*/ 0.0);

	DrawManipulators(PDI, RenderAPI, LightToWorld);
}

double FSphereLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::sphere_light_component* Sphere = Cast<verse::sphere_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Sphere);
	}

	return 0.0;
}

verse::sphere_light_component* FSphereLightComponentVisualizer::ResolveSphereLightComponent() const
{
	return UE::InteractiveVisualizers::ResolveObjectFromRow<verse::sphere_light_component>(Row);
}

TOptional<FLightManipulatorHandleDesc> FSphereLightComponentVisualizer::DescribeHandle(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::sphere_light_component* Sphere = ResolveSphereLightComponent();
	if (Sphere == nullptr)
	{
		return {};
	}

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return DescribeAttenuationRadiusHandle(GetAttenuationRadiusOrDefault(*Sphere));

	case EManipulatorHandle::SourceRadius:
		// Off the forward axis, so it never fights the attenuation handle for the pick.
		return DescribeSourceHandle(Sphere->GetSourceRadius(Eaccessor{}), FVector::YAxisVector);
	}

	checkNoEntry();
	return {};
}

TOptional<FText> FSphereLightComponentVisualizer::GetHandleToolTipText(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::sphere_light_component* Sphere = ResolveSphereLightComponent();
	if (Sphere == nullptr)
	{
		return {};
	}

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusToolTip(GetAttenuationRadiusOrDefault(*Sphere));

	case EManipulatorHandle::SourceRadius:
		return FText::Format(
			LOCTEXT("SourceRadiusToolTip", "Source Radius: {0}"),
			FormatHandleValue(Sphere->GetSourceRadius(Eaccessor{})));
	}

	checkNoEntry();
	return {};
}

TSharedPtr<UE::InteractiveVisualizers::ITransformer> FSphereLightComponentVisualizer::MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const
{
	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusTransformer(Row);

	case EManipulatorHandle::SourceRadius:
		return MakeSourceRadiusTransformer(Row, Placement.OutwardAxisLocal);
	}

	checkNoEntry();
	return {};
}

//////////////////////////////////////////////////////////////////////////
// Capsule
void FCapsuleLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::capsule_light_component* Capsule = Cast<verse::capsule_light_component>(&Light);
	if (Capsule == nullptr)
	{
		return;
	}

	DrawAttenuationSphere(PDI, LightToWorld, GetAttenuationRadiusOrDefault(*Capsule));
	DrawSourceCapsule(PDI, LightToWorld, Capsule->GetSourceRadius(Eaccessor{}), Capsule->GetSourceLength(Eaccessor{}));

	DrawManipulators(PDI, RenderAPI, LightToWorld);
}

double FCapsuleLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::capsule_light_component* Capsule = Cast<verse::capsule_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Capsule);
	}

	return 0.0;
}

verse::capsule_light_component* FCapsuleLightComponentVisualizer::ResolveCapsuleLightComponent() const
{
	return UE::InteractiveVisualizers::ResolveObjectFromRow<verse::capsule_light_component>(Row);
}

TOptional<FLightManipulatorHandleDesc> FCapsuleLightComponentVisualizer::DescribeHandle(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::capsule_light_component* Capsule = ResolveCapsuleLightComponent();
	if (Capsule == nullptr)
	{
		return {};
	}

	const double SourceRadius = Capsule->GetSourceRadius(Eaccessor{});

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return DescribeAttenuationRadiusHandle(GetAttenuationRadiusOrDefault(*Capsule));

	case EManipulatorHandle::SourceRadius:
		return DescribeSourceHandle(SourceRadius, FVector::YAxisVector);

	case EManipulatorHandle::SourceLength:
		// On the drawn capsule's tip, so the handle tracks the cap rather than sitting inside it.
		return DescribeSourceHandle(0.5 * Capsule->GetSourceLength(Eaccessor{}) + SourceRadius, FVector::ZAxisVector);
	}

	checkNoEntry();
	return {};
}

TOptional<FText> FCapsuleLightComponentVisualizer::GetHandleToolTipText(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::capsule_light_component* Capsule = ResolveCapsuleLightComponent();
	if (Capsule == nullptr)
	{
		return {};
	}

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusToolTip(GetAttenuationRadiusOrDefault(*Capsule));

	case EManipulatorHandle::SourceRadius:
		return FText::Format(
			LOCTEXT("SourceRadiusToolTip", "Source Radius: {0}"),
			FormatHandleValue(Capsule->GetSourceRadius(Eaccessor{})));

	case EManipulatorHandle::SourceLength:
		// The length, not the half-length plus radius the handle sits at.
		return FText::Format(
			LOCTEXT("SourceLengthToolTip", "Source Length: {0}"),
			FormatHandleValue(Capsule->GetSourceLength(Eaccessor{})));
	}

	checkNoEntry();
	return {};
}

TSharedPtr<UE::InteractiveVisualizers::ITransformer> FCapsuleLightComponentVisualizer::MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const
{
	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusTransformer(Row);

	case EManipulatorHandle::SourceRadius:
		return MakeSourceRadiusTransformer(Row, Placement.OutwardAxisLocal);

	case EManipulatorHandle::SourceLength:
		return MakeSourceLengthTransformer(Row, Placement.OutwardAxisLocal);
	}

	checkNoEntry();
	return {};
}

//////////////////////////////////////////////////////////////////////////
// Rect
void FRectLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::rect_light_component* Rect = Cast<verse::rect_light_component>(&Light);
	if (Rect == nullptr)
	{
		return;
	}

	DrawAttenuationSphere(PDI, LightToWorld, GetAttenuationRadiusOrDefault(*Rect));

	const double SourceWidth = Rect->GetSourceWidth(Eaccessor{});
	const double SourceHeight = Rect->GetSourceHeight(Eaccessor{});

	// Source rectangle, in the light's YZ plane (matches FRectLightComponentVisualizer).
	const FBox SourceBox(
		FVector(0.0, -0.5 * SourceWidth, -0.5 * SourceHeight),
		FVector(0.0, 0.5 * SourceWidth, 0.5 * SourceHeight));
	DrawWireBox(&PDI, LightToWorld.ToMatrixNoScale(), SourceBox, SourceColor, SDPG_World);

	// Barn doors: four flaps hinged on the rectangle edges, opening by BarnDoorAngle over BarnDoorLength.
	const double AngleRadians = FMath::DegreesToRadians(GetDrawnBarnDoorAngleDegrees(*Rect));
	const double BarnDoorLength = Rect->GetBarnDoorLength(Eaccessor{});
	const double BarnDepth = FMath::Cos(AngleRadians) * BarnDoorLength;
	const double BarnExtent = FMath::Sin(AngleRadians) * BarnDoorLength;

	const auto DrawBarnRect = [&PDI, &LightToWorld](const FVector& P0, const FVector& P1, const FVector& P2, const FVector& P3)
	{
		const FVector TP0 = LightToWorld.TransformPosition(P0);
		const FVector TP1 = LightToWorld.TransformPosition(P1);
		const FVector TP2 = LightToWorld.TransformPosition(P2);
		const FVector TP3 = LightToWorld.TransformPosition(P3);
		PDI.DrawLine(TP0, TP1, SourceColor, SDPG_World);
		PDI.DrawLine(TP1, TP2, SourceColor, SDPG_World);
		PDI.DrawLine(TP2, TP3, SourceColor, SDPG_World);
		PDI.DrawLine(TP3, TP0, SourceColor, SDPG_World);
	};

	const double HalfW = 0.5 * SourceWidth;
	const double HalfH = 0.5 * SourceHeight;

	// +Width flap
	DrawBarnRect(
		FVector(0.0, HalfW, -HalfH), FVector(0.0, HalfW, HalfH),
		FVector(BarnDepth, HalfW + BarnExtent, HalfH + BarnExtent), FVector(BarnDepth, HalfW + BarnExtent, -HalfH - BarnExtent));
	// +Height flap
	DrawBarnRect(
		FVector(0.0, -HalfW, HalfH), FVector(0.0, HalfW, HalfH),
		FVector(BarnDepth, HalfW + BarnExtent, HalfH + BarnExtent), FVector(BarnDepth, -HalfW - BarnExtent, HalfH + BarnExtent));
	// -Width flap
	DrawBarnRect(
		FVector(0.0, -HalfW, -HalfH), FVector(0.0, -HalfW, HalfH),
		FVector(BarnDepth, -HalfW - BarnExtent, HalfH + BarnExtent), FVector(BarnDepth, -HalfW - BarnExtent, -HalfH - BarnExtent));
	// -Height flap
	DrawBarnRect(
		FVector(0.0, -HalfW, -HalfH), FVector(0.0, HalfW, -HalfH),
		FVector(BarnDepth, HalfW + BarnExtent, -HalfH - BarnExtent), FVector(BarnDepth, -HalfW - BarnExtent, -HalfH - BarnExtent));

	DrawManipulators(PDI, RenderAPI, LightToWorld);
}

double FRectLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::rect_light_component* Rect = Cast<verse::rect_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Rect);
	}

	return 0.0;
}

verse::rect_light_component* FRectLightComponentVisualizer::ResolveRectLightComponent() const
{
	return UE::InteractiveVisualizers::ResolveObjectFromRow<verse::rect_light_component>(Row);
}

TOptional<FLightManipulatorHandleDesc> FRectLightComponentVisualizer::DescribeHandle(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::rect_light_component* Rect = ResolveRectLightComponent();
	if (Rect == nullptr)
	{
		return {};
	}

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return DescribeAttenuationRadiusHandle(GetAttenuationRadiusOrDefault(*Rect));

	case EManipulatorHandle::SourceWidth:
		return DescribeSourceHandle(0.5 * Rect->GetSourceWidth(Eaccessor{}), FVector::YAxisVector);

	case EManipulatorHandle::SourceHeight:
		return DescribeSourceHandle(0.5 * Rect->GetSourceHeight(Eaccessor{}), FVector::ZAxisVector);

	case EManipulatorHandle::BarnDoorLength:
	{
		// Hung from the flap opposite the width handle, so the two cannot meet on a rectangle with no width.
		const FVector HingeLocal = -0.5 * Rect->GetSourceWidth(Eaccessor{}) * FVector::YAxisVector;
		const FVector FlapDirectionLocal = GetRadialHandleOffsetLocal(GetDrawnBarnDoorAngleDegrees(*Rect), 1.0, -FVector::YAxisVector);
		const FVector LocalPosition = HingeLocal + Rect->GetBarnDoorLength(Eaccessor{}) * FlapDirectionLocal;

		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = LocalPosition,
				.OutwardAxisLocal = FlapDirectionLocal
			},
			.GuideLine = MakeGuideLine(HingeLocal, LocalPosition)
		};
	}

	case EManipulatorHandle::BarnDoorAngle:
	{
		// On the height pair's far flap, for the same reason, and swinging about that flap's hinge.
		const double AngleDegrees = GetDrawnBarnDoorAngleDegrees(*Rect);
		const double BarnDoorLength = Rect->GetBarnDoorLength(Eaccessor{});
		const FVector OutwardAxisLocal = -FVector::ZAxisVector;
		const FVector HingeLocal = -0.5 * Rect->GetSourceHeight(Eaccessor{}) * FVector::ZAxisVector;

		// The guide stops where the flap does, so it shows travel the handle can actually make.
		return FLightManipulatorHandleDesc
		{
			.Placement =
			{
				.LocalPosition = HingeLocal
					+ GetRadialHandleOffsetLocal(AngleDegrees, BarnDoorLength, OutwardAxisLocal),
				.OutwardAxisLocal = OutwardAxisLocal
			},
			.GuideArc = MakeGuideArc(HingeLocal, OutwardAxisLocal, BarnDoorLength, AngleDegrees, GetRectLightBarnDoorMaxAngle())
		};
	}
	}

	checkNoEntry();
	return {};
}

TOptional<FText> FRectLightComponentVisualizer::GetHandleToolTipText(EManipulatorHandle Handle) const
{
	using namespace LightComponentVisualizerLocals;

	verse::rect_light_component* Rect = ResolveRectLightComponent();
	if (Rect == nullptr)
	{
		return {};
	}

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusToolTip(GetAttenuationRadiusOrDefault(*Rect));

	case EManipulatorHandle::SourceWidth:
		// The full dimension, not the half-extent the handle sits at.
		return FText::Format(
			LOCTEXT("SourceWidthToolTip", "Source Width: {0}"),
			FormatHandleValue(Rect->GetSourceWidth(Eaccessor{})));

	case EManipulatorHandle::SourceHeight:
		return FText::Format(
			LOCTEXT("SourceHeightToolTip", "Source Height: {0}"),
			FormatHandleValue(Rect->GetSourceHeight(Eaccessor{})));

	case EManipulatorHandle::BarnDoorLength:
		return FText::Format(
			LOCTEXT("BarnDoorLengthToolTip", "Barn Door Length: {0}"),
			FormatHandleValue(Rect->GetBarnDoorLength(Eaccessor{})));

	case EManipulatorHandle::BarnDoorAngle:
		// The authored angle, not the drawn one: a drag can write past where the renderer stops opening the flap.
		return FText::Format(
			LOCTEXT("BarnDoorAngleToolTip", "Barn Door Angle: {0}\u00B0"),
			FormatHandleValue(Rect->GetBarnDoorAngleDegrees(Eaccessor{})));
	}

	checkNoEntry();
	return {};
}

TSharedPtr<UE::InteractiveVisualizers::ITransformer> FRectLightComponentVisualizer::MakeHandleTransformer(EManipulatorHandle Handle, const UE::InteractiveVisualizers::FVisualizerHandle& Placement) const
{
	verse::rect_light_component* Rect = ResolveRectLightComponent();
	if (Rect == nullptr)
	{
		return {};
	}

	switch (Handle)
	{
	case EManipulatorHandle::AttenuationRadius:
		return MakeAttenuationRadiusTransformer(Row);

	case EManipulatorHandle::SourceWidth:
		return MakeSourceWidthTransformer(Row, Placement.OutwardAxisLocal);

	case EManipulatorHandle::SourceHeight:
		return MakeSourceHeightTransformer(Row, Placement.OutwardAxisLocal);

	case EManipulatorHandle::BarnDoorLength:
		return MakeBarnDoorLengthTransformer(Row, Placement.OutwardAxisLocal);

	case EManipulatorHandle::BarnDoorAngle:
		// Captured here rather than per frame, so the flap cannot lengthen under the swing.
		return MakeBarnDoorAngleTransformer(Row, Rect->GetBarnDoorLength(Eaccessor{}), Placement.OutwardAxisLocal);
	}

	checkNoEntry();
	return {};
}

//////////////////////////////////////////////////////////////////////////
// Directional (debug arrow - no engine visualizer to match)
void FDirectionalLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	if (Cast<verse::directional_light_component>(&Light) == nullptr)
	{
		return;
	}

	// Arrow along the light's forward (+X) axis to show emission direction.
	DrawDirectionalArrow(&PDI, LightToWorld.ToMatrixNoScale(), DirectionalArrowColor, DirectionalArrowLength, DirectionalArrowSize, SDPG_World);
}

double FDirectionalLightComponentVisualizer::GetBoundingRadius(verse::light_component& /*Light*/) const
{
	// Directional lights have no attenuation; bound the debug arrow so pivot math (if ever enabled) stays sane.
	return LightComponentVisualizerLocals::DirectionalArrowLength;
}

} // namespace UE::InteractiveVisualizers::Entity

#undef LOCTEXT_NAMESPACE
