// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/LightComponentVisualizer.h"
#include "ShowFlags/EditorShowFlags.h"

#include "CapsuleLightEntityComponent.h"
#include "ComponentVisualizers/VerseHandleProperties.h"
#include "Components/RectLightComponent.h"
#include "HAL/IConsoleManager.h"
#include "DirectionalLightEntityComponent.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "LightEntityComponent.h"
#include "Math/Axis.h"
#include "Math/Box.h"
#include "PrimitiveDrawingUtils.h"
#include "RectLightEntityComponent.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "SEditorViewport.h"
#include "ShowFlags.h"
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
	bool bEnableLightManipulators = true;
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
	constexpr FColor CullingBarnDoorColor(255, 0, 0, 255);

	constexpr float DirectionalArrowLength = 200.0f;
	constexpr float DirectionalArrowSize = 20.0f;

	// Fixed rather than scaled by the attenuation radius, so the toggle stays the same object to click.
	constexpr double CastShadowsArrowLength = 200.0;
	constexpr double CastShadowsArrowSize = 20.0;

	constexpr FColor CastShadowsEnabledColor(255, 220, 130);
	constexpr FColor CastShadowsDisabledColor(110, 110, 110);

	/** What the light renders with when its optional _AttenuationRadius holds none. */
	constexpr double DefaultAttenuationRadius = verse::light_component::UnsetAttenuationRadius;

	/** The UIMin on ULocalLightComponent::AttenuationRadius. No ceiling: its UIMax is not a property clamp. */
	constexpr double MinDraggableAttenuationRadius = 8.0;

	/** The UIMin shared by the point and rect light source dimensions. No ceiling, as above. */
	constexpr double MinDraggableSourceSize = 0.0;

	/** URectLightComponent::SetBarnDoorLength's own floor. */
	constexpr double MinDraggableBarnDoorLength = 0.1;

	/** The verse default, used as a floor so a rectangle dragged to nothing cannot freeze the flap. */
	constexpr double DefaultBarnDoorLength = 20.0;

	constexpr double MinBarnDoorAngleDegrees = 0.0;
	constexpr double MaxBarnDoorAngleDegrees = 90.0;

	/** Verse authoring range; the renderer's wider 88.9 clamp is only a safety limit. */
	constexpr double MinOuterConeAngleDegrees = 1.0;
	constexpr double MaxOuterConeAngleDegrees = 80.0;
	constexpr double MinInnerConeAngleDegrees = 0.0;
	constexpr double MaxInnerConeAngleDegrees = 80.0;

	/** Placement floor only: on the axis a cone handle coincides with the attenuation one and loses the pick. */
	constexpr double MinConeHandleAngleDegrees = 2.0;

	/** Held off the origin, so a source shape dragged to zero still leaves something to grab. */
	constexpr double MinSourceHandleOffset = 2.0;

	/** A handle on a half extent: the drawn shape grows from both sides, so the value moves twice as fast. */
	constexpr double HalfExtentValuePerUnitOffset = 2.0;

	/** Floors the depth a unit of flap length contributes, so a flap opened flat leaves its handle in front of the source. */
	constexpr double MinBarnDoorDepthPerUnitLength = 0.25;

	template <typename TLight>
	double GetAttenuationRadiusOrDefault(TLight& Light)
	{
		return Light.GetAttenuationRadius(Eaccessor{}).Get(DefaultAttenuationRadius);
	}

	/** Held at the inner cone angle, so a drag cannot push past it and drag it down in turn. */
	double GetMinDraggableOuterConeAngleDegrees(verse::spot_light_component& Spot)
	{
		return FMath::Max(MinOuterConeAngleDegrees, Spot.GetInnerConeAngleDegrees(Eaccessor{}));
	}

	double GetMaxDraggableInnerConeAngleDegrees(verse::spot_light_component& Spot)
	{
		return FMath::Min(MaxInnerConeAngleDegrees, Spot.GetOuterConeAngleDegrees(Eaccessor{}));
	}

	/** Past the renderer's clamp the flap stops opening, so a handle placed on the authored angle would drift off it. */
	double GetDrawnBarnDoorAngleDegrees(verse::rect_light_component& Rect)
	{
		return FMath::Clamp<double>(Rect.GetBarnDoorAngleDegrees(Eaccessor{}), MinBarnDoorAngleDegrees, GetRectLightBarnDoorMaxAngle());
	}

	/** Owned by the legacy rect light visualizer in the ComponentVisualizers module, which does not export it. */
	bool ShouldVisualizeCullingBarnDoors()
	{
		// Looked up again while missing, since the owning module may load after the first draw.
		static const IConsoleVariable* VisualizeCullingBarnDoorsCVar = nullptr;
		if (VisualizeCullingBarnDoorsCVar == nullptr)
		{
			VisualizeCullingBarnDoorsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RectLight.VisualizeCullingBarnDoors"));
		}

		return VisualizeCullingBarnDoorsCVar != nullptr && VisualizeCullingBarnDoorsCVar->GetInt() != 0;
	}

	/** Corners are in light space. */
	void DrawBarnRect(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, const FVector& P0, const FVector& P1, const FVector& P2, const FVector& P3, const FColor& Color)
	{
		const FVector TP0 = LightToWorld.TransformPosition(P0);
		const FVector TP1 = LightToWorld.TransformPosition(P1);
		const FVector TP2 = LightToWorld.TransformPosition(P2);
		const FVector TP3 = LightToWorld.TransformPosition(P3);
		PDI.DrawLine(TP0, TP1, Color, SDPG_World);
		PDI.DrawLine(TP1, TP2, Color, SDPG_World);
		PDI.DrawLine(TP2, TP3, Color, SDPG_World);
		PDI.DrawLine(TP3, TP0, Color, SDPG_World);
	}

	/** The barn doors the renderer culls the light with; same corners as the legacy FRectLightComponentVisualizer. */
	void DrawCullingBarnDoors(FPrimitiveDrawInterface& PDI, const FTransform& LightToWorld, verse::rect_light_component& Rect)
	{
		const float SourceWidth = static_cast<float>(Rect.GetSourceWidth(Eaccessor{}));
		const float SourceHeight = static_cast<float>(Rect.GetSourceHeight(Eaccessor{}));
		const float BarnDoorLength = static_cast<float>(Rect.GetBarnDoorLength(Eaccessor{}));
		const float AttenuationRadius = static_cast<float>(GetAttenuationRadiusOrDefault(Rect));
		const float AngleRadians = FMath::DegreesToRadians(static_cast<float>(GetDrawnBarnDoorAngleDegrees(Rect)));

		float HorizontalBarnExtent = 0.0f;
		float HorizontalBarnDepth = 0.0f;
		CalculateRectLightCullingBarnExtentAndDepth(SourceWidth, BarnDoorLength, AngleRadians, AttenuationRadius, HorizontalBarnExtent, HorizontalBarnDepth);

		TStaticArray<FVector, 8> HorizontalCorners;
		CalculateRectLightBarnCorners(SourceWidth, SourceHeight, HorizontalBarnExtent, HorizontalBarnDepth, HorizontalCorners);

		DrawBarnRect(PDI, LightToWorld, HorizontalCorners[0], HorizontalCorners[2], HorizontalCorners[3], HorizontalCorners[1], CullingBarnDoorColor);
		DrawBarnRect(PDI, LightToWorld, HorizontalCorners[4], HorizontalCorners[6], HorizontalCorners[7], HorizontalCorners[5], CullingBarnDoorColor);

		float VerticalBarnExtent = 0.0f;
		float VerticalBarnDepth = 0.0f;
		CalculateRectLightCullingBarnExtentAndDepth(SourceHeight, BarnDoorLength, AngleRadians, AttenuationRadius, VerticalBarnExtent, VerticalBarnDepth);

		TStaticArray<FVector, 8> VerticalCorners;
		CalculateRectLightBarnCorners(SourceWidth, SourceHeight, VerticalBarnExtent, VerticalBarnDepth, VerticalCorners);

		DrawBarnRect(PDI, LightToWorld, VerticalCorners[0], VerticalCorners[4], VerticalCorners[6], VerticalCorners[2], CullingBarnDoorColor);
		DrawBarnRect(PDI, LightToWorld, VerticalCorners[5], VerticalCorners[7], VerticalCorners[3], VerticalCorners[1], CullingBarnDoorColor);
	}

	/** Depth of the frustum's outer rectangle, per unit of flap length. */
	double GetBarnDoorDepthPerUnitLength(verse::rect_light_component& Rect)
	{
		const double DrawnAngleRadians = FMath::DegreesToRadians(GetDrawnBarnDoorAngleDegrees(Rect));

		return FMath::Max(FMath::Cos(DrawnAngleRadians), MinBarnDoorDepthPerUnitLength);
	}

	/** Every local light declares one, under the same name. */
	FText MakeAttenuationRadiusToolTip(double AttenuationRadius)
	{
		return FText::Format(LOCTEXT("AttenuationRadiusToolTip", "Attenuation Radius: {0}"), FormatVisualizerHandleValue(AttenuationRadius));
	}

	/** Shared by the sphere and the capsule. */
	FText MakeSourceRadiusToolTip(double SourceRadius)
	{
		return FText::Format(LOCTEXT("SourceRadiusToolTip", "Source Radius: {0}"), FormatVisualizerHandleValue(SourceRadius));
	}

	FVisualizerScalarPropertyRef MakeAttenuationRadiusProperty()
	{
		return MakeVerseScalarProperty(
			TEXT("_AttenuationRadius"),
			{ .MinValue = MinDraggableAttenuationRadius, .ValueWhenUnset = DefaultAttenuationRadius },
			LOCTEXT("SetAttenuationRadius", "Set Attenuation Radius"));
	}

	FVisualizerScalarPropertyRef MakeSourceExtentProperty(const TCHAR* VersePropertyName, const FText& TransactionLabel)
	{
		return MakeVerseScalarProperty(
			VersePropertyName,
			{ .MinValue = MinDraggableSourceSize },
			TransactionLabel);
	}

	FVisualizerScalarPropertyRef MakeOuterConeAngleProperty()
	{
		return MakeVerseScalarProperty(
			TEXT("_OuterConeAngleDegrees"),
			{
				.MaxValue = MaxOuterConeAngleDegrees,
				.GetMinValue = [](UObject& Object) { return GetMinDraggableOuterConeAngleDegrees(*CastChecked<verse::spot_light_component>(&Object)); }
			},
			LOCTEXT("SetOuterConeAngle", "Set Outer Cone Angle"));
	}

	FVisualizerScalarPropertyRef MakeInnerConeAngleProperty()
	{
		return MakeVerseScalarProperty(
			TEXT("_InnerConeAngleDegrees"),
			{
				.MinValue = MinInnerConeAngleDegrees,
				.GetMaxValue = [](UObject& Object) { return GetMaxDraggableInnerConeAngleDegrees(*CastChecked<verse::spot_light_component>(&Object)); }
			},
			LOCTEXT("SetInnerConeAngle", "Set Inner Cone Angle"));
	}

	FVisualizerFlagPropertyRef MakeCastShadowsProperty()
	{
		// The storage field, not the accessor-backed alias that shares its display name.
		return MakeVerseFlagProperty(TEXT("_CastShadows"), true, LOCTEXT("ToggleCastShadows", "Toggle Cast Shadows"));
	}

	FVisualizerScalarPropertyRef MakeBarnDoorLengthProperty()
	{
		return MakeVerseScalarProperty(
			TEXT("_BarnDoorLength"),
			{
				.MinValue = MinDraggableBarnDoorLength,
				.GetMaxValue = [](UObject& Object)
				{
					// A flap longer than the rectangle it hangs from stops reading as a barn door.
					verse::rect_light_component& Target = *CastChecked<verse::rect_light_component>(&Object);
					return FMath::Max3(DefaultBarnDoorLength, Target.GetSourceWidth(Eaccessor{}), Target.GetSourceHeight(Eaccessor{}));
				}
			},
			LOCTEXT("SetBarnDoorLength", "Set Barn Door Length"));
	}

	FVisualizerScalarPropertyRef MakeBarnDoorAngleProperty()
	{
		return MakeVerseScalarProperty(
			TEXT("_BarnDoorAngleDegrees"),
			{ .MinValue = MinBarnDoorAngleDegrees, .MaxValue = MaxBarnDoorAngleDegrees },
			LOCTEXT("SetBarnDoorAngle", "Set Barn Door Angle"));
	}

	FVisualizerHandlePreset MakeAttenuationRadiusHandle(UE::Editor::DataStorage::RowHandle Row, double AttenuationRadius, const FVisualizerScalarPropertyRef& Property)
	{
		return MakeDistanceHandle(
			Row,
			{
				.Value = AttenuationRadius,
				.OutwardAxisLocal = FVector::XAxisVector,
				.Display = { .ToolTip = MakeAttenuationRadiusToolTip(AttenuationRadius) }
			},
			Property);
	}

	/** ToolTip reports Value, which is the full dimension rather than the extent the handle may sit on. */
	FVisualizerHandlePreset MakeSourceExtentHandle(
		UE::Editor::DataStorage::RowHandle Row,
		double Value,
		const FText& ToolTip,
		double ValuePerUnitOffset,
		const FVector& AnchorLocal,
		const FVector& OutwardAxisLocal,
		const FVisualizerScalarPropertyRef& Property)
	{
		return MakeDistanceHandle(
			Row,
			{
				.Value = Value,
				.AnchorLocal = AnchorLocal,
				.OutwardAxisLocal = OutwardAxisLocal,
				.ValuePerUnitOffset = ValuePerUnitOffset,
				.MinOffsetForPlacement = MinSourceHandleOffset,
				.Display = { .ToolTip = ToolTip }
			},
			Property);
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

	const FSceneView* SceneView = RenderAPI->GetSceneView();
	if (IsHiddenByLightRadiusShowFlag() && SceneView != nullptr && !SceneView->Family->EngineShowFlags.As<FEditorShowFlags>().LightRadius)
	{
		return;
	}

	DrawLight(*PDI, *RenderAPI, GetWorldTransformNoScale(*Light), *Light);
}

bool FLightComponentVisualizerBase::IsDrawnInActiveViewport() const
{
	if (!IsHiddenByLightRadiusShowFlag() || GEditor == nullptr)
	{
		return true;
	}

	// Hit tests run in the viewport under the cursor; the active one takes over once a drag leaves it.
	const FEditorViewportClient* ActiveViewportClient = nullptr;
	const FViewport* ActiveViewport = GEditor->GetActiveViewport();
	for (const FEditorViewportClient* ViewportClient : GEditor->GetAllViewportClients())
	{
		if (ViewportClient == nullptr)
		{
			continue;
		}

		const TSharedPtr<SEditorViewport> ViewportWidget = ViewportClient->GetEditorViewportWidget();
		if (ViewportWidget.IsValid() && ViewportWidget->IsHovered())
		{
			return ViewportClient->EngineShowFlags.As<FEditorShowFlags>().LightRadius;
		}

		if (ViewportClient->Viewport == ActiveViewport)
		{
			ActiveViewportClient = ViewportClient;
		}
	}

	return ActiveViewportClient == nullptr || ActiveViewportClient->EngineShowFlags.As<FEditorShowFlags>().LightRadius;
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

//////////////////////////////////////////////////////////////////////////
// Spot
FSpotLightComponentVisualizer::FSpotLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow)
	: TLightManipulatorVisualizer(InRow)
	, AttenuationRadiusProperty(LightComponentVisualizerLocals::MakeAttenuationRadiusProperty())
	, OuterConeAngleProperty(LightComponentVisualizerLocals::MakeOuterConeAngleProperty())
	, InnerConeAngleProperty(LightComponentVisualizerLocals::MakeInnerConeAngleProperty())
	, CastShadowsProperty(LightComponentVisualizerLocals::MakeCastShadowsProperty())
{
}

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

	Handles.DrawManipulators(PDI, RenderAPI);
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

void FSpotLightComponentVisualizer::DescribeHandles(FHandleEntries& OutEntries) const
{
	using namespace LightComponentVisualizerLocals;

	verse::spot_light_component* Spot = ResolveSpotLightComponent();
	if (Spot == nullptr)
	{
		return;
	}

	const double AttenuationRadius = GetAttenuationRadiusOrDefault(*Spot);
	const double OuterConeAngleDegrees = Spot->GetOuterConeAngleDegrees(Eaccessor{});
	const double InnerConeAngleDegrees = Spot->GetInnerConeAngleDegrees(Eaccessor{});

	// On the spherical cap the visualizer draws. The inner pair is perpendicular to the outer, so they never overlap.
	AppendAngleHandles(ESpotLightHandleKind::OuterCone, Row,
		{
			.AngleDegrees = OuterConeAngleDegrees,
			.Radius = AttenuationRadius,
			.MinAngleForPlacementDegrees = MinConeHandleAngleDegrees,
			.GuideMinDegrees = GetMinDraggableOuterConeAngleDegrees(*Spot),
			.GuideMaxDegrees = MaxOuterConeAngleDegrees,
			.Display = { .ToolTip = FText::Format(LOCTEXT("OuterConeAngleToolTip", "Outer Cone Angle: {0}\u00B0"), FormatVisualizerHandleValue(OuterConeAngleDegrees)) }
		},
		MakeMirroredHandleAxes(FVector::YAxisVector),
		OuterConeAngleProperty,
		OutEntries);

	AppendAngleHandles(ESpotLightHandleKind::InnerCone, Row,
		{
			.AngleDegrees = InnerConeAngleDegrees,
			.Radius = AttenuationRadius,
			.MinAngleForPlacementDegrees = MinConeHandleAngleDegrees,
			.GuideMinDegrees = MinInnerConeAngleDegrees,
			.GuideMaxDegrees = GetMaxDraggableInnerConeAngleDegrees(*Spot),
			.Display = { .ToolTip = FText::Format(LOCTEXT("InnerConeAngleToolTip", "Inner Cone Angle: {0}\u00B0"), FormatVisualizerHandleValue(InnerConeAngleDegrees)) }
		},
		MakeMirroredHandleAxes(FVector::ZAxisVector),
		InnerConeAngleProperty,
		OutEntries);

	OutEntries.Add(FHandleEntry
	{
		.Id = { ESpotLightHandleKind::AttenuationRadius },
		.Preset = MakeAttenuationRadiusHandle(Row, AttenuationRadius, AttenuationRadiusProperty)
	});

	// Shares its start with the attenuation handle, which keeps that point because a point beats a segment.
	const FVector StartLocal = AttenuationRadius * FVector::XAxisVector;
	FVisualizerHandlePreset CastShadowsHandle = MakeFlagHandle(Row,
		{
			.LocalPosition = StartLocal,
			.LocalEndPosition = StartLocal + CastShadowsArrowLength * FVector::XAxisVector,
			.OutwardAxisLocal = FVector::XAxisVector
		},
		CastShadowsProperty);
	CastShadowsHandle.Glyph.Emplace<FVisualizerHandleGlyphArrow>(FVisualizerHandleGlyphArrow{ .Length = CastShadowsArrowLength, .HeadSize = CastShadowsArrowSize });

	const bool bCastShadows = ReadFlagOrDefault(*CastShadowsProperty, *Spot);
	CastShadowsHandle.Style.NormalColor = bCastShadows ? CastShadowsEnabledColor : CastShadowsDisabledColor;

	// The action, not the state: the arrow already carries the state in its color.
	CastShadowsHandle.ToolTip = bCastShadows
		? LOCTEXT("DisableCastShadowsToolTip", "Disable Cast Shadows")
		: LOCTEXT("EnableCastShadowsToolTip", "Enable Cast Shadows");

	OutEntries.Add(FHandleEntry{ .Id = { ESpotLightHandleKind::CastShadows }, .Preset = MoveTemp(CastShadowsHandle) });
}

//////////////////////////////////////////////////////////////////////////
// Sphere
FSphereLightComponentVisualizer::FSphereLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow)
	: TLightManipulatorVisualizer(InRow)
	, AttenuationRadiusProperty(LightComponentVisualizerLocals::MakeAttenuationRadiusProperty())
	, SourceRadiusProperty(LightComponentVisualizerLocals::MakeSourceExtentProperty(TEXT("_SourceRadius"), LOCTEXT("SetSourceRadius", "Set Source Radius")))
{
}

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

	Handles.DrawManipulators(PDI, RenderAPI);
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

void FSphereLightComponentVisualizer::DescribeHandles(FHandleEntries& OutEntries) const
{
	using namespace LightComponentVisualizerLocals;

	verse::sphere_light_component* Sphere = ResolveSphereLightComponent();
	if (Sphere == nullptr)
	{
		return;
	}

	const double SourceRadius = Sphere->GetSourceRadius(Eaccessor{});

	OutEntries.Add(FHandleEntry
	{
		.Id = ESphereLightHandle::AttenuationRadius,
		.Preset = MakeAttenuationRadiusHandle(Row, GetAttenuationRadiusOrDefault(*Sphere), AttenuationRadiusProperty)
	});

	// Off the forward axis, so it never fights the attenuation handle for the pick.
	OutEntries.Add(FHandleEntry
	{
		.Id = ESphereLightHandle::SourceRadius,
		.Preset = MakeSourceExtentHandle(Row, SourceRadius, MakeSourceRadiusToolTip(SourceRadius), 1.0, FVector::ZeroVector, FVector::YAxisVector, SourceRadiusProperty)
	});
}

//////////////////////////////////////////////////////////////////////////
// Capsule
FCapsuleLightComponentVisualizer::FCapsuleLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow)
	: TLightManipulatorVisualizer(InRow)
	, AttenuationRadiusProperty(LightComponentVisualizerLocals::MakeAttenuationRadiusProperty())
	, SourceRadiusProperty(LightComponentVisualizerLocals::MakeSourceExtentProperty(TEXT("_SourceRadius"), LOCTEXT("SetSourceRadius", "Set Source Radius")))
	, SourceLengthProperty(LightComponentVisualizerLocals::MakeSourceExtentProperty(TEXT("_SourceLength"), LOCTEXT("SetSourceLength", "Set Source Length")))
{
}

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

	Handles.DrawManipulators(PDI, RenderAPI);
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

void FCapsuleLightComponentVisualizer::DescribeHandles(FHandleEntries& OutEntries) const
{
	using namespace LightComponentVisualizerLocals;

	verse::capsule_light_component* Capsule = ResolveCapsuleLightComponent();
	if (Capsule == nullptr)
	{
		return;
	}

	const double SourceRadius = Capsule->GetSourceRadius(Eaccessor{});
	const double SourceLength = Capsule->GetSourceLength(Eaccessor{});

	OutEntries.Add(FHandleEntry
	{
		.Id = ECapsuleLightHandle::AttenuationRadius,
		.Preset = MakeAttenuationRadiusHandle(Row, GetAttenuationRadiusOrDefault(*Capsule), AttenuationRadiusProperty)
	});
	OutEntries.Add(FHandleEntry
	{
		.Id = ECapsuleLightHandle::SourceRadius,
		.Preset = MakeSourceExtentHandle(Row, SourceRadius, MakeSourceRadiusToolTip(SourceRadius), 1.0, FVector::ZeroVector, FVector::YAxisVector, SourceRadiusProperty)
	});

	// Anchored on the cap, so the handle tracks the drawn capsule's tip rather than sitting inside it.
	OutEntries.Add(FHandleEntry
	{
		.Id = ECapsuleLightHandle::SourceLength,
		.Preset = MakeSourceExtentHandle(
			Row,
			SourceLength,
			FText::Format(LOCTEXT("SourceLengthToolTip", "Source Length: {0}"), FormatVisualizerHandleValue(SourceLength)),
			HalfExtentValuePerUnitOffset,
			SourceRadius * FVector::ZAxisVector,
			FVector::ZAxisVector,
			SourceLengthProperty)
	});
}

//////////////////////////////////////////////////////////////////////////
// Rect
FRectLightComponentVisualizer::FRectLightComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow)
	: TLightManipulatorVisualizer(InRow)
	, AttenuationRadiusProperty(LightComponentVisualizerLocals::MakeAttenuationRadiusProperty())
	, SourceWidthProperty(LightComponentVisualizerLocals::MakeSourceExtentProperty(TEXT("_SourceWidth"), LOCTEXT("SetSourceWidth", "Set Source Width")))
	, SourceHeightProperty(LightComponentVisualizerLocals::MakeSourceExtentProperty(TEXT("_SourceHeight"), LOCTEXT("SetSourceHeight", "Set Source Height")))
	, BarnDoorLengthProperty(LightComponentVisualizerLocals::MakeBarnDoorLengthProperty())
	, BarnDoorAngleProperty(LightComponentVisualizerLocals::MakeBarnDoorAngleProperty())
{
}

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

	const double HalfW = 0.5 * SourceWidth;
	const double HalfH = 0.5 * SourceHeight;

	// +Width flap
	DrawBarnRect(PDI, LightToWorld,
		FVector(0.0, HalfW, -HalfH), FVector(0.0, HalfW, HalfH),
		FVector(BarnDepth, HalfW + BarnExtent, HalfH + BarnExtent), FVector(BarnDepth, HalfW + BarnExtent, -HalfH - BarnExtent),
		SourceColor);
	// +Height flap
	DrawBarnRect(PDI, LightToWorld,
		FVector(0.0, -HalfW, HalfH), FVector(0.0, HalfW, HalfH),
		FVector(BarnDepth, HalfW + BarnExtent, HalfH + BarnExtent), FVector(BarnDepth, -HalfW - BarnExtent, HalfH + BarnExtent),
		SourceColor);
	// -Width flap
	DrawBarnRect(PDI, LightToWorld,
		FVector(0.0, -HalfW, -HalfH), FVector(0.0, -HalfW, HalfH),
		FVector(BarnDepth, -HalfW - BarnExtent, HalfH + BarnExtent), FVector(BarnDepth, -HalfW - BarnExtent, -HalfH - BarnExtent),
		SourceColor);
	// -Height flap
	DrawBarnRect(PDI, LightToWorld,
		FVector(0.0, -HalfW, -HalfH), FVector(0.0, HalfW, -HalfH),
		FVector(BarnDepth, HalfW + BarnExtent, -HalfH - BarnExtent), FVector(BarnDepth, -HalfW - BarnExtent, -HalfH - BarnExtent),
		SourceColor);

	if (ShouldVisualizeCullingBarnDoors())
	{
		DrawCullingBarnDoors(PDI, LightToWorld, *Rect);
	}

	Handles.DrawManipulators(PDI, RenderAPI);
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

void FRectLightComponentVisualizer::DescribeHandles(FHandleEntries& OutEntries) const
{
	using namespace LightComponentVisualizerLocals;

	verse::rect_light_component* Rect = ResolveRectLightComponent();
	if (Rect == nullptr)
	{
		return;
	}

	const double SourceWidth = Rect->GetSourceWidth(Eaccessor{});
	const double SourceHeight = Rect->GetSourceHeight(Eaccessor{});
	const double BarnDoorLength = Rect->GetBarnDoorLength(Eaccessor{});

	OutEntries.Add(FHandleEntry
	{
		.Id = ERectLightHandle::AttenuationRadius,
		.Preset = MakeAttenuationRadiusHandle(Row, GetAttenuationRadiusOrDefault(*Rect), AttenuationRadiusProperty)
	});
	OutEntries.Add(FHandleEntry
	{
		.Id = ERectLightHandle::SourceWidth,
		.Preset = MakeSourceExtentHandle(
			Row,
			SourceWidth,
			FText::Format(LOCTEXT("SourceWidthToolTip", "Source Width: {0}"), FormatVisualizerHandleValue(SourceWidth)),
			HalfExtentValuePerUnitOffset,
			FVector::ZeroVector,
			FVector::YAxisVector,
			SourceWidthProperty)
	});
	OutEntries.Add(FHandleEntry
	{
		.Id = ERectLightHandle::SourceHeight,
		.Preset = MakeSourceExtentHandle(
			Row,
			SourceHeight,
			FText::Format(LOCTEXT("SourceHeightToolTip", "Source Height: {0}"), FormatVisualizerHandleValue(SourceHeight)),
			HalfExtentValuePerUnitOffset,
			FVector::ZeroVector,
			FVector::ZAxisVector,
			SourceHeightProperty)
	});

	// Centre of the frustum's outer rectangle, on the forward axis at the flaps' depth.
	OutEntries.Add(FHandleEntry
	{
		.Id = ERectLightHandle::BarnDoorLength,
		.Preset = MakeDistanceHandle(Row,
			{
				.Value = BarnDoorLength,
				.OutwardAxisLocal = FVector::XAxisVector,
				.ValuePerUnitOffset = 1.0 / GetBarnDoorDepthPerUnitLength(*Rect),
				.Display = { .ToolTip = FText::Format(LOCTEXT("BarnDoorLengthToolTip", "Barn Door Length: {0}"), FormatVisualizerHandleValue(BarnDoorLength)) }
			},
			BarnDoorLengthProperty)
	});

	// On the near height flap, swinging about that flap's hinge. The guide stops where the flap does.
	OutEntries.Add(FHandleEntry
	{
		.Id = ERectLightHandle::BarnDoorAngle,
		.Preset = MakeAngleHandle(Row,
			{
				.AngleDegrees = GetDrawnBarnDoorAngleDegrees(*Rect),
				.AnchorLocal = -0.5 * SourceHeight * FVector::ZAxisVector,
				.TowardsAxisLocal = -FVector::ZAxisVector,
				.Radius = BarnDoorLength,
				.GuideMinDegrees = MinBarnDoorAngleDegrees,
				.GuideMaxDegrees = GetRectLightBarnDoorMaxAngle(),
				// The authored angle, not the drawn one: a drag can write past where the renderer stops opening the flap.
				.Display = { .ToolTip = FText::Format(LOCTEXT("BarnDoorAngleToolTip", "Barn Door Angle: {0}\u00B0"), FormatVisualizerHandleValue(Rect->GetBarnDoorAngleDegrees(Eaccessor{}))) }
			},
			BarnDoorAngleProperty)
	});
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

	DrawDirectionalArrow(&PDI, LightToWorld.ToMatrixNoScale(), DirectionalArrowColor, DirectionalArrowLength, DirectionalArrowSize, SDPG_World);
}

double FDirectionalLightComponentVisualizer::GetBoundingRadius(verse::light_component& /*Light*/) const
{
	return LightComponentVisualizerLocals::DirectionalArrowLength;
}

} // namespace UE::InteractiveVisualizers::Entity

#undef LOCTEXT_NAMESPACE
