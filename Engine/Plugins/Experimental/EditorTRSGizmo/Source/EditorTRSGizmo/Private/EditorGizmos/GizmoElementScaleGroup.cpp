// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementScaleGroup.h"

#include "BaseGizmos/GizmoElementBox.h"
#include "EditorGizmoElementSharedPrivate.h"
#include "EditorGizmos/EditorGizmoMath.h"
#include "GizmoElementScaleAxis.h"
#include "ToolDataVisualizer.h"

DEFINE_LOG_CATEGORY_STATIC(LogGizmoElementScaleGroup, Log, All);

namespace UE::Editor::InteractiveToolsFramework::Private
{
	namespace GizmoElementScaleAxisSetLocals
	{
		UGizmoElementScaleAxis::FDeltaParameters MakeAxisDeltaParameters(const UGizmoElementScaleGroup::FDeltaParameters& InGroupParameters, const EAxis::Type InAxis)
		{
			UGizmoElementScaleAxis::FDeltaParameters AxisDeltaParameters;
			AxisDeltaParameters.Transform = InGroupParameters.Transform;
			AxisDeltaParameters.TransformLocation2D = InGroupParameters.TransformLocation2D;
			AxisDeltaParameters.Scale = InGroupParameters.DeltaScale.GetComponentForAxis(InAxis);
			AxisDeltaParameters.CoordinateSystem = InGroupParameters.CoordinateSystem;
			AxisDeltaParameters.PlaneNormal = InGroupParameters.PlaneNormal;
			AxisDeltaParameters.PlaneIntersectionPoint = InGroupParameters.PlaneIntersectionPoint;
			AxisDeltaParameters.bIsIndirectInteraction = InGroupParameters.bIsIndirectInteraction;
			AxisDeltaParameters.AxisList = InGroupParameters.AxisList;

			AxisDeltaParameters.AxisDirection =
				InGroupParameters.CoordinateSystem == EToolContextCoordinateSystem::Local
				? InGroupParameters.Transform.GetUnitAxis(InAxis)
				: GetAxisVector(InAxis);

			return AxisDeltaParameters;
		}
	}
}

void FGizmoElementScaleAxisStyleOverride::ApplyTo(FGizmoElementScaleAxisStyle& InOutStyle) const
{
	using namespace UE::Editor::InteractiveToolsFramework;

	if (Colors.IsSet())
	{
		ApplyColorOverrides(InOutStyle.Colors, Colors.GetValue());
	}

	if (Materials.IsSet())
	{
		ApplyMaterialOverrides(InOutStyle.Materials, Materials.GetValue());
	}

	if (VertexColorMaterial.IsSet())
	{
		InOutStyle.VertexColorMaterial = VertexColorMaterial.GetValue();
	}
}

void FGizmoElementScalePlanarStyleOverride::ApplyTo(FGizmoElementScalePlanarStyle& InOutStyle) const
{
	using namespace UE::Editor::InteractiveToolsFramework;

	if (Colors.IsSet())
	{
		ApplyColorOverrides(InOutStyle.Colors, Colors.GetValue());
	}

	if (Materials.IsSet())
	{
		ApplyMaterialOverrides(InOutStyle.Materials, Materials.GetValue());
	}

	if (VertexColorMaterial.IsSet())
	{
		InOutStyle.VertexColorMaterial = VertexColorMaterial.GetValue();
	}
}

void UGizmoElementScaleGroup::DrawDebug(IToolsContextRenderAPI* RenderAPI, const FGizmoDebugSettings& InSettings, const uint32 InPartId)
{
	if (InPartId == 0)
	{
		ForEachAxisElement([&](UGizmoElementScaleAxis* InAxisElement)
    	{
    		if (InAxisElement && InAxisElement->GetElementInteractionState() != EGizmoElementInteractionState::None)
			{
				InAxisElement->DrawDebug(RenderAPI, InSettings);
			}
    	});
	}
	else
	{
		ForEachSubElementRecursive([&](UGizmoElementBase* InElement)
		{
			if (UGizmoElementScaleAxis* ScaleAxisElement = Cast<UGizmoElementScaleAxis>(InElement))
			{
				ScaleAxisElement->DrawDebug(RenderAPI, InSettings);
			}
			// We're interacting with a specific part, but not a scale axis
			else
			{
				FToolDataVisualizer Draw;
				Draw.BeginFrame(RenderAPI);
				{
					// @todo:
					// const FVector Origin = DebugData.StartTransform.GetLocation();
					// const FVector Origin = FVector::ZeroVector;
					// const FVector PlaneNormal = InteractionState.Plane.GetNormal();
					//
					// Draw.DrawGrid(
					// 	Origin,
					// 	PlaneNormal,
					// 	FVector::OneVector * 100,
					// 	FLinearColor::Gray,
					// 	1, false);
					//
					// constexpr float PointSize = 20.0f;
					//
					// Draw.DrawPoint(InteractionState.PlaneCurrentPosition, FLinearColor::Red, PointSize, false);
					//
					// Draw.DrawPoint(InteractionState.PlaneStartPosition, FLinearColor::Blue, PointSize, false);
					// Draw.DrawPoint(InteractionState.PlaneCurrentPosition, FLinearColor::Green, PointSize, false);
					//
					// Draw.DrawCircle(
					// 	Origin,
					// 	PlaneNormal,
					// 	static_cast<float>(InteractionState.StartRadius),
					// 	128,
					// 	FLinearColor::Blue,
					// 	0,
					// 	false);
					//
					// Draw.DrawCircle(
					// 	Origin,
					// 	PlaneNormal,
					// 	static_cast<float>(InteractionState.CurrentRadius),
					// 	128,
					// 	FLinearColor::Red,
					// 	0,
					// 	false);
				}
				Draw.EndFrame();
			}
		},
		InPartId);
	}
}

void UGizmoElementScaleGroup::SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext)
{
	GizmoViewContext = InGizmoViewContext;

	if (!bIsValid)
	{
		return;
	}

	ForEachAxisElement([&](UGizmoElementScaleAxis* InAxisElement)
	{
		InAxisElement->SetGizmoViewContext(GizmoViewContext);
	});
}

void UGizmoElementScaleGroup::SetWidgetHost(IToolkitHost* const InWidgetHost)
{
	if (!bIsValid)
	{
		return;
	}

	ForEachAxisElement([&](UGizmoElementScaleAxis* InAxisElement)
	{
		InAxisElement->SetWidgetHost(InWidgetHost);
	});
}

void UGizmoElementScaleGroup::SetAxisEnabled(const EAxisList::Type InAxisListToEnable)
{
	auto SetAxisEnabled = [&](UGizmoElementScaleAxis* InAxisElement, const EAxisList::Type InSingleAxis)
	{
		const bool bEnableAxis = static_cast<uint8>(InAxisListToEnable) & static_cast<uint8>(InSingleAxis);
		InAxisElement->SetEnabled(bEnableAxis);
	};

	SetAxisEnabled(AxisXElement, EAxisList::X);
	SetAxisEnabled(AxisYElement, EAxisList::Y);
	SetAxisEnabled(AxisZElement, EAxisList::Z);
}

void UGizmoElementScaleGroup::SetPlanarEnabled(const EAxisList::Type InAxisListToEnable)
{
	auto SetPlanarEnabled = [&](UGizmoElementBox* InPlanarElement, const EAxisList::Type InPlaneNormalAxis)
	{
		const bool bEnablePlanar = static_cast<uint8>(InAxisListToEnable) & static_cast<uint8>(InPlaneNormalAxis);
		InPlanarElement->SetEnabled(bEnablePlanar);
	};

	SetPlanarEnabled(PlanarXYElement, EAxisList::X);
	SetPlanarEnabled(PlanarYZElement, EAxisList::Y);
	SetPlanarEnabled(PlanarXZElement, EAxisList::Z);
}

const FGizmoElementScaleStyle& UGizmoElementScaleGroup::GetStyle() const
{
	return Style;
}

void UGizmoElementScaleGroup::SetStyle(
	const FGizmoElementScaleStyle& InStyle,
	const FGizmoElementScaleAxisStyleOverride& InAxisStyleX,
	const FGizmoElementScaleAxisStyleOverride& InAxisStyleY,
	const FGizmoElementScaleAxisStyleOverride& InAxisStyleZ,
	const FGizmoElementScalePlanarStyleOverride& InPlanarStyleXY,
	const FGizmoElementScalePlanarStyleOverride& InPlanarStyleYZ,
	const FGizmoElementScalePlanarStyleOverride& InPlanarStyleXZ)
{
	Style = InStyle;
	AxisXStyle = InAxisStyleX;
	AxisYStyle = InAxisStyleY;
	AxisZStyle = InAxisStyleZ;
	PlanarXYStyle = InPlanarStyleXY;
	PlanarYZStyle = InPlanarStyleYZ;
	PlanarXZStyle = InPlanarStyleXZ;

	ApplyStyle();
}

const FGizmoElementScaleInteraction& UGizmoElementScaleGroup::GetInteraction() const
{
	return Interaction;
}

void UGizmoElementScaleGroup::SetInteraction(const FGizmoElementScaleInteraction& InInteraction)
{
	Interaction = InInteraction;

	ApplyInteraction();
}

UE::Geometry::FFrame3d UGizmoElementScaleGroup::MakePlane(const FTransform& InTransform, const UGizmoViewContext* InViewContext, const EToolContextCoordinateSystem InCoordinateSystem, const EAxisList::Type InAxisList) const
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;
	
	return MakeTransformedPlaneForAxisList(
		InTransform,
		InViewContext,
		InCoordinateSystem,
		InAxisList,
		[this](const EAxisList::Type AxisList) -> const UGizmoElementBox*
		{
			return GetPlanarElement(AxisList);
		},
		[this](const EAxisList::Type AxisList) -> const IPlaneProvider*
		{
			return GetAxisElement(EAxis::FromAxisList(AxisList));
		});
}

void UGizmoElementScaleGroup::SetUniformEnabled(const bool bInEnable)
{
	UniformElement->SetEnabled(bInEnable);
}

void UGizmoElementScaleGroup::Setup(
	const uint32 InPartId,
	const FGizmoElementScaleStyle& InStyle,
	const FAxisParameters& InAxisX,
	const FAxisParameters& InAxisY,
	const FAxisParameters& InAxisZ,
	const FPlanarParameters& InPlanarXY,
	const FPlanarParameters& InPlanarYZ,
	const FPlanarParameters& InPlanarXZ,
	const uint32 InUniformPartId)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private::GizmoElementScaleAxisSetLocals;

	if (AxisXElement && AxisYElement && AxisZElement)
	{
		return;
	}

	// Axis Elements
	{
		auto MakeAxisElement = [&](const FAxisParameters& InParameters)
		{
			FGizmoElementScaleAxisStyle AxisStyle = InStyle.AxisStyle;
			InParameters.StyleOverride.ApplyTo(AxisStyle);

			UGizmoElementScaleAxis* AxisElement = NewObject<UGizmoElementScaleAxis>();
			AxisElement->Setup(
				InParameters.PartId,
				InParameters.Axis,
				AxisStyle);

			AxisElement->SetGizmoViewContext(GizmoViewContext);

			return AxisElement;
		};

		AxisXElement = MakeAxisElement(InAxisX);
		AxisYElement = MakeAxisElement(InAxisY);
		AxisZElement = MakeAxisElement(InAxisZ);

		Add(AxisXElement);
		Add(AxisYElement);
		Add(AxisZElement);
	}

	// Planar Elements
	{
		auto MakePlanarElement = [&](const FPlanarParameters& InParameters)
		{
			using namespace UE::Editor::InteractiveToolsFramework::Private;

			FGizmoElementScalePlanarStyle PlanarStyle = InStyle.PlanarStyle;
			InParameters.StyleOverride.ApplyTo(PlanarStyle);

			const EAxisList::Type PlaneNormalAxis = GetPlaneNormalAxis(InParameters.Axis);

			FVector Normal;
			FVector Up;
			FVector Side;
			GetAxisBasis<FVector::FReal>(PlaneNormalAxis, Normal, Up, Side);

			UGizmoElementBox* BoxElement = NewObject<UGizmoElementBox>();
			BoxElement->SetPartIdentifier(InParameters.PartId, true);
			BoxElement->SetUpDirection(Up);
			BoxElement->SetSideDirection(Side);
			BoxElement->SetViewDependentType(EGizmoElementViewDependentType::Plane);
			BoxElement->SetViewDependentAxis(Normal);

			return BoxElement;
		};

		PlanarXYElement = MakePlanarElement(InPlanarXY);
		PlanarYZElement = MakePlanarElement(InPlanarYZ);
		PlanarXZElement = MakePlanarElement(InPlanarXZ);

		Add(PlanarXYElement);
		Add(PlanarYZElement);
		Add(PlanarXZElement);
	}

	// Uniform Element
	{
		UniformElement = NewObject<UGizmoElementBox>();
		UniformElement->SetPartIdentifier(InUniformPartId, true);
		UniformElement->SetHitPriority(10);
		UniformElement->SetCenter(FVector::ZeroVector);
		UniformElement->SetUpDirection(FVector::UpVector);
		UniformElement->SetSideDirection(FVector::RightVector);

		Add(UniformElement);
	}

	SetPartIdentifier(InPartId, true);

	bIsValid = true;

	SetStyle(
		InStyle,
		InAxisX.StyleOverride,
		InAxisY.StyleOverride,
		InAxisZ.StyleOverride,
		InPlanarXY.StyleOverride,
		InPlanarYZ.StyleOverride,
		InPlanarXZ.StyleOverride);

	UpdateElements();
}

void UGizmoElementScaleGroup::UpdateElements()
{
	if (!bIsValid)
	{
		return;
	}
}

void UGizmoElementScaleGroup::BeginDelta(const FDeltaParameters& InParameters)
{
	bIsShowingDelta = true;
	StartState.Initialize(InParameters);
	CurrentState = StartState;

	ForEachAxisElementByList([&](UGizmoElementScaleAxis* InAxisElement, const EAxis::Type InAxis)
	{
		if (InAxisElement)
		{
			using namespace UE::Editor::InteractiveToolsFramework::Private::GizmoElementScaleAxisSetLocals;
			const UGizmoElementScaleAxis::FDeltaParameters AxisDeltaParameters = MakeAxisDeltaParameters(InParameters, InAxis);

			InAxisElement->BeginDelta(AxisDeltaParameters);
		}
	},
	StartState.AxisList);

	// Update State
	UpdateDelta(InParameters);
}

void UGizmoElementScaleGroup::UpdateDelta(const FDeltaParameters& InParameters)
{
	CurrentState.Update(InParameters);

	ForEachAxisElementByList([&](UGizmoElementScaleAxis* InAxisElement, const EAxis::Type InAxis)
	{
		if (InAxisElement)
		{
			using namespace UE::Editor::InteractiveToolsFramework::Private::GizmoElementScaleAxisSetLocals;
			const UGizmoElementScaleAxis::FDeltaParameters AxisDeltaParameters = MakeAxisDeltaParameters(InParameters, InAxis);

			InAxisElement->UpdateDelta(AxisDeltaParameters);
		}
	},
	StartState.AxisList);
}

void UGizmoElementScaleGroup::EndDelta()
{
	bIsShowingDelta = false;
	StartState = CurrentState;

	ForEachAxisElementByList([&](UGizmoElementScaleAxis* InAxisElement, const EAxis::Type InAxis)
	{
		if (InAxisElement)
		{
			InAxisElement->EndDelta();
		}
	},
	StartState.AxisList);
}

void UGizmoElementScaleGroup::FState::Initialize(const FDeltaParameters& InParameters)
{
	Transform = InParameters.Transform;
	TransformLocation2D = InParameters.TransformLocation2D;
	Scale = InParameters.DeltaScale;
	PlaneNormal = InParameters.PlaneNormal;
	PlaneIntersectionPoint = InParameters.PlaneIntersectionPoint;
	AxisList = InParameters.AxisList;
	bIsSingleAxis = UE::Editor::InteractiveToolsFramework::Private::IsAxisSingular(AxisList);
}

void UGizmoElementScaleGroup::FState::Update(const FDeltaParameters& InParameters)
{
	Transform = InParameters.Transform;
	TransformLocation2D = InParameters.TransformLocation2D;
	Scale = InParameters.DeltaScale;
	PlaneIntersectionPoint = InParameters.PlaneIntersectionPoint;
}

UGizmoElementScaleAxis* UGizmoElementScaleGroup::GetAxisElement(const EAxis::Type InAxis) const
{
	switch (InAxis)
	{
	case EAxis::X:
	if (ensure(AxisXElement))
	{
		return AxisXElement;
	}
	break;

	case EAxis::Y:
	if (ensure(AxisYElement))
	{
		return AxisYElement;
	}
	break;

	case EAxis::Z:
	if (ensure(AxisZElement))
	{
		return AxisZElement;
	}
	break;

	default:
		return nullptr;
	}

	return nullptr;
}

UGizmoElementBox* UGizmoElementScaleGroup::GetPlanarElement(const EAxisList::Type InAxis) const
{
	switch (InAxis)
	{
	case EAxisList::XY:
	if (ensure(PlanarXYElement))
	{
		return PlanarXYElement;
	}
	break;

	case EAxisList::YZ:
	if (ensure(PlanarYZElement))
	{
		return PlanarYZElement;
	}
	break;

	case EAxisList::XZ:
	if (ensure(PlanarXZElement))
	{
		return PlanarXZElement;
	}
	break;

	default:
		return nullptr;
	}

	return nullptr;
}

void UGizmoElementScaleGroup::ForEachAxisElement(const TFunctionRef<void(UGizmoElementScaleAxis* InElement)>& InFunc)
{
	if (AxisXElement)
	{
		InFunc(AxisXElement);
	}

	if (AxisYElement)
	{
		InFunc(AxisYElement);
	}

	if (AxisZElement)
	{
		InFunc(AxisZElement);
	}
}

void UGizmoElementScaleGroup::ForEachAxisElementByList(const TFunctionRef<void(UGizmoElementScaleAxis* InElement, const EAxis::Type InAxis)>& InFunc, const EAxisList::Type InAxisList) const
{
	auto CallOnElement = [&](UGizmoElementScaleAxis* InElement, const EAxis::Type InAxis, const EAxisList::Type InAxisXYZ, const EAxisList::Type InAxisLUF)
	{
		if ((EnumHasAnyFlags(InAxisList, InAxisXYZ)
			|| EnumHasAnyFlags(InAxisList, InAxisLUF))
			&& InElement)
		{
			InFunc(InElement, InAxis);
		}
	};

	CallOnElement(AxisXElement, EAxis::X, EAxisList::X, EAxisList::Forward);
	CallOnElement(AxisYElement, EAxis::Y, EAxisList::Y, EAxisList::Left);
	CallOnElement(AxisZElement, EAxis::Z, EAxisList::Z, EAxisList::Up);
}

void UGizmoElementScaleGroup::ApplyStyle()
{
	if (!bIsValid)
	{
		return;
	}

	if (Style.Colors.Default.IsSet())
	{
		SetVertexColor(Style.Colors.Default.GetValue());
	}

	auto UpdateAxisElement = [&](UGizmoElementScaleAxis* InAxisElement, const FGizmoElementScaleAxisStyleOverride& InAxisStyleOverride)
	{
		if (!ensure(InAxisElement))
		{
			return;
		}

		FGizmoElementScaleAxisStyle AxisStyle = Style.AxisStyle;
		InAxisStyleOverride.ApplyTo(AxisStyle);

		InAxisElement->SetStyle(AxisStyle);
	};

	auto UpdatePlanarElement = [&, SizeCoefficient = Style.SizeCoefficient.Get(1.0f)](UGizmoElementBox* InPlanarElement, const FGizmoElementScalePlanarStyleOverride& InPlanarStyleOverride)
	{
		if (!ensure(InPlanarElement))
		{
			return;
		}

		FGizmoElementScalePlanarStyle PlanarStyle = Style.PlanarStyle;
		InPlanarStyleOverride.ApplyTo(PlanarStyle);

		const FVector UpDirection = InPlanarElement->GetUpDirection();
		const FVector SideDirection = InPlanarElement->GetSideDirection();

		const FVector PlanarHandleCenter = (UpDirection + SideDirection) * (PlanarStyle.OffsetFromOrigin) * SizeCoefficient;

		InPlanarElement->SetCenter(PlanarHandleCenter);
		InPlanarElement->SetDimensions(FVector(PlanarStyle.Thickness, PlanarStyle.Size * PlanarStyle.SizeMultiplier, PlanarStyle.Size * PlanarStyle.SizeMultiplier) * SizeCoefficient);

		using namespace UE::Editor::InteractiveToolsFramework;

		ApplyMaterialsToElement(InPlanarElement, PlanarStyle.Materials);
		ApplyColorsToElement(InPlanarElement, PlanarStyle.Colors);

		InPlanarElement->SetPixelHitDistanceThreshold(PlanarStyle.PixelHitDistanceThreshold);
	};

	auto UpdateUniformElement = [&](UGizmoElementBox* InUniformElement)
	{
		if (!ensure(InUniformElement))
		{
			return;
		}

		const float SizeCoefficient = Style.SizeCoefficient.Get(1.0f);

		UniformElement->SetDimensions(FVector(Style.UniformStyle.Size, Style.UniformStyle.Size * Style.UniformStyle.SizeMultiplier, Style.UniformStyle.Size * Style.UniformStyle.SizeMultiplier) * SizeCoefficient);

		using namespace UE::Editor::InteractiveToolsFramework;

		ApplyMaterialsToElement(InUniformElement, Style.UniformStyle.Materials);
		ApplyColorsToElement(InUniformElement, Style.UniformStyle.Colors);

		UniformElement->SetPixelHitDistanceThreshold(Style.UniformStyle.PixelHitDistanceThreshold);
	};

	UpdateAxisElement(AxisXElement, AxisXStyle);
	UpdateAxisElement(AxisYElement, AxisYStyle);
	UpdateAxisElement(AxisZElement, AxisZStyle);

	UpdatePlanarElement(PlanarXYElement, PlanarXYStyle);
	UpdatePlanarElement(PlanarYZElement, PlanarYZStyle);
	UpdatePlanarElement(PlanarXZElement, PlanarXZStyle);

	UpdateUniformElement(UniformElement);
}

void UGizmoElementScaleGroup::ApplyInteraction()
{
	if (!bIsValid)
	{
		return;
	}

	auto UpdateAxisElement = [&](UGizmoElementScaleAxis* InAxisElement, const FGizmoElementScaleInteraction& InInteraction)
	{
		if (!ensure(InAxisElement))
		{
			return;
		}

		InAxisElement->SetInteraction(InInteraction);
	};

	UpdateAxisElement(AxisXElement, Interaction);
	UpdateAxisElement(AxisYElement, Interaction);
	UpdateAxisElement(AxisZElement, Interaction);
}
