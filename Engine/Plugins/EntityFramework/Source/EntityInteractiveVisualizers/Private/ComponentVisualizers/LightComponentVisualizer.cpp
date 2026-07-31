// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/LightComponentVisualizer.h"

#include "CapsuleLightEntityComponent.h"
#include "Components/RectLightComponent.h"
#include "DataStorage/Features.h"
#include "DirectionalLightEntityComponent.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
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

namespace UE::InteractiveVisualizers::Entity
{

namespace LightComponentVisualizerLocals
{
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

	// Fallback cone/sphere length used when a light has no explicit attenuation radius
	constexpr double DefaultAttenuationRadius = 1000.0;

	constexpr float DirectionalArrowLength = 200.0f;
	constexpr float DirectionalArrowSize = 20.0f;

	/** Attenuation radius from the verse accessor, falling back to the engine default when it is unset. */
	template <typename TLight>
	double GetAttenuationRadiusOrDefault(TLight& Light)
	{
		return Light.GetAttenuationRadius(Eaccessor{}).Get(DefaultAttenuationRadius);
	}
}

FLightComponentVisualizerBase::FLightComponentVisualizerBase(UE::Editor::DataStorage::RowHandle InRow)
	: Row(InRow)
{
}

verse::light_component* FLightComponentVisualizerBase::ResolveLightComponent() const
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (DataStorage == nullptr || !DataStorage->IsRowAvailable(Row))
	{
		return nullptr;
	}

	if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
	{
		return Cast<verse::light_component>(ObjectColumn->Object.Get());
	}
	return nullptr;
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

	DrawWireCapsule(&PDI, LightToWorld.GetTranslation(),
		LightToWorld.GetUnitAxis(EAxis::X), LightToWorld.GetUnitAxis(EAxis::Y), LightToWorld.GetUnitAxis(EAxis::Z),
		SourceColor, SourceRadius, 0.5 * SourceLength + SourceRadius, CapsuleSides, SDPG_World);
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

	DrawLight(*PDI, GetWorldTransformNoScale(*Light), *Light);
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
	// Local-space bounds enclosing the light's extent. Only consumed by transform/pivot code, which is inactive
	// here because these visualizers do not provide an ISelector.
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

//////////////////////////////////////////////////////////////////////////
// Spot

void FSpotLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::spot_light_component* Spot = Cast<verse::spot_light_component>(&Light);
	if (Spot == nullptr)
	{
		return;
	}

	const double AttenuationRadius = GetAttenuationRadiusOrDefault(*Spot);
	const double OuterConeAngle = Spot->GetOuterConeAngleDegrees(Eaccessor{});
	const double InnerConeAngle = Spot->GetInnerConeAngleDegrees(Eaccessor{});

	DrawWireSphereCappedCone(&PDI, LightToWorld, AttenuationRadius, OuterConeAngle,
		ConeSides, ArcFrequency, CapSegments, OuterConeColor, SDPG_World);
	DrawWireSphereCappedCone(&PDI, LightToWorld, AttenuationRadius, InnerConeAngle,
		ConeSides, ArcFrequency, CapSegments, InnerConeColor, SDPG_World);
}

double FSpotLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::spot_light_component* Spot = Cast<verse::spot_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Spot);
	}

	return 0.0;
}

//////////////////////////////////////////////////////////////////////////
// Sphere

void FSphereLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::sphere_light_component* Sphere = Cast<verse::sphere_light_component>(&Light);
	if (Sphere == nullptr)
	{
		return;
	}

	DrawAttenuationSphere(PDI, LightToWorld, GetAttenuationRadiusOrDefault(*Sphere));
	DrawSourceCapsule(PDI, LightToWorld, Sphere->GetSourceRadius(Eaccessor{}), /*SourceLength*/ 0.0);
}

double FSphereLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::sphere_light_component* Sphere = Cast<verse::sphere_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Sphere);
	}

	return 0.0;
}

//////////////////////////////////////////////////////////////////////////
// Capsule

void FCapsuleLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	verse::capsule_light_component* Capsule = Cast<verse::capsule_light_component>(&Light);
	if (Capsule == nullptr)
	{
		return;
	}

	DrawAttenuationSphere(PDI, LightToWorld, GetAttenuationRadiusOrDefault(*Capsule));
	DrawSourceCapsule(PDI, LightToWorld, Capsule->GetSourceRadius(Eaccessor{}), Capsule->GetSourceLength(Eaccessor{}));
}

double FCapsuleLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::capsule_light_component* Capsule = Cast<verse::capsule_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Capsule);
	}

	return 0.0;
}

//////////////////////////////////////////////////////////////////////////
// Rect

void FRectLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const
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
	const float BarnMaxAngle = GetRectLightBarnDoorMaxAngle();
	const float AngleRad = FMath::DegreesToRadians(FMath::Clamp(static_cast<float>(Rect->GetBarnDoorAngleDegrees(Eaccessor{})), 0.0f, BarnMaxAngle));
	const double BarnDoorLength = Rect->GetBarnDoorLength(Eaccessor{});
	const double BarnDepth = FMath::Cos(AngleRad) * BarnDoorLength;
	const double BarnExtent = FMath::Sin(AngleRad) * BarnDoorLength;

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
}

double FRectLightComponentVisualizer::GetBoundingRadius(verse::light_component& Light) const
{
	if (verse::rect_light_component* Rect = Cast<verse::rect_light_component>(&Light))
	{
		return LightComponentVisualizerLocals::GetAttenuationRadiusOrDefault(*Rect);
	}

	return 0.0;
}

//////////////////////////////////////////////////////////////////////////
// Directional (debug arrow - no engine visualizer to match)

void FDirectionalLightComponentVisualizer::DrawLight(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::light_component& Light) const
{
	using namespace LightComponentVisualizerLocals;

	if (Cast<verse::directional_light_component>(&Light) == nullptr)
	{
		return;
	}

	// Arrow along the light's forward (+X) axis to show emission direction.
	DrawDirectionalArrow(&PDI, LightToWorld.ToMatrixNoScale(), DirectionalArrowColor,
		DirectionalArrowLength, DirectionalArrowSize, SDPG_World);
}

double FDirectionalLightComponentVisualizer::GetBoundingRadius(verse::light_component& /*Light*/) const
{
	// Directional lights have no attenuation; bound the debug arrow so pivot math (if ever enabled) stays sane.
	return LightComponentVisualizerLocals::DirectionalArrowLength;
}

} // namespace UE::InteractiveVisualizers::Entity
