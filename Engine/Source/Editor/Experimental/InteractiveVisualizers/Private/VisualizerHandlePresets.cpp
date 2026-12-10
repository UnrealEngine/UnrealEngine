// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualizerHandlePresets.h"

#include "Math/RotationMatrix.h"
#include "PrimitiveDrawInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "ScopedTransaction.h"
#include "VisualizerRowUtils.h"

namespace UE::InteractiveVisualizers
{

namespace VisualizerHandlePresetsLocals
{
	/**
	 * Slides the handle round its circle: Sin Angle = Sin InitialAngle + Offset / Radius. The offset is the
	 * handle's own travel along the drag axis, so the handle stays under the cursor for the whole sweep, unlike
	 * the tangent mapping a flat cap would give, which runs the handle off to infinity towards a quarter turn.
	 * The angle itself climbs quickly per unit of drag near a quarter turn, where the circle turns tangent to
	 * the drag axis and the handle has almost no travel left to give.
	 *
	 * InitialAngleDegrees belongs in [-90, 90], the branch Asin inverts through. A wider sweep folds about the
	 * quarter turn on the first tick of a drag, so a handle needing one wants a different mapping.
	 */
	double MapRadialAngleDragToValue(double InitialAngleDegrees, double Offset, double Radius)
	{
		if (Radius <= 0.0)
		{
			return InitialAngleDegrees;
		}

		const double InitialSine = FMath::Sin(FMath::DegreesToRadians(InitialAngleDegrees));

		// Clamped only to keep Asin in domain; the property owns the angle limits.
		const double Sine = FMath::Clamp(InitialSine + Offset / Radius, -1.0, 1.0);

		return FMath::RadiansToDegrees(FMath::Asin(Sine));
	}

	/** The value a drag of LocalOffset has reached, from the value the gesture started at. */
	double MapDragToValue(const FVisualizerDragMapping& Mapping, double InitialValue, const FVector& LocalOffset)
	{
		const double Offset = FVector::DotProduct(LocalOffset, Mapping.OutwardAxisLocal);

		switch (Mapping.Kind)
		{
		case EVisualizerDragMapping::Distance:
			return InitialValue + Mapping.ValuePerUnitOffset * Offset;

		case EVisualizerDragMapping::RadialAngle:
			return MapRadialAngleDragToValue(InitialValue, Offset, Mapping.Radius);
		}

		checkNoEntry();
		return InitialValue;
	}

	/** Drags a scalar the handle measures directly, in display units throughout. */
	class FScalarTransformer final : public TPropertyTransformer<UObject, double>
	{
	public:
		FScalarTransformer(UE::Editor::DataStorage::RowHandle InRow, const FVisualizerScalarPropertyRef& InProperty, const FVisualizerDragMapping& InMapping)
			: TPropertyTransformer<UObject, double>(InRow)
			, Property(InProperty)
			, Mapping(InMapping)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return Property->TransactionLabel;
		}

	private:
		/** Only the hooks the drag cannot do without: the limits are optional, and an unset one goes unbounded. */
		virtual bool CanBeginEdit(UObject& Object) const override
		{
			if (!Property->Read || !Property->Write)
			{
				return false;
			}

			return !Property->IsResolved || Property->IsResolved(Object);
		}

		virtual double ReadValue(UObject& Object) const override
		{
			const double Authored = Property->Read(Object).Get(Property->ValueWhenUnset);
			return Property->ToDisplay ? Property->ToDisplay(Authored) : Authored;
		}

		virtual double MapOffsetToValue(UObject& Object, const double& InInitialValue, const FVector& LocalOffset) const override
		{
			return MapDragToValue(Mapping, InInitialValue, LocalOffset);
		}

		virtual void WriteValue(UObject& Object, const double& Value, EPropertyWritePhase Phase) const override
		{
			const TOptional<double> Authored = Property->FromDisplay ? Property->FromDisplay(Value) : TOptional<double>(Value);
			if (!Authored.IsSet())
			{
				return;
			}

			const TOptional<double> MinValue = Property->GetMinValue ? TOptional<double>(Property->GetMinValue(Object)) : TOptional<double>();
			const TOptional<double> MaxValue = Property->GetMaxValue ? TOptional<double>(Property->GetMaxValue(Object)) : TOptional<double>();

			// An empty range has no value to write, where clamping would settle on whichever bound it met first.
			if (MinValue.IsSet() && MaxValue.IsSet() && MaxValue.GetValue() < MinValue.GetValue())
			{
				return;
			}

			double Clamped = Authored.GetValue();
			if (MinValue.IsSet())
			{
				Clamped = FMath::Max(Clamped, MinValue.GetValue());
			}

			if (MaxValue.IsSet())
			{
				Clamped = FMath::Min(Clamped, MaxValue.GetValue());
			}

			Property->Write(Object, Clamped, Phase);

			if (Property->OnWritten)
			{
				Property->OnWritten(Object, Clamped, Phase);
			}
		}

		const FVisualizerScalarPropertyRef Property;
		const FVisualizerDragMapping Mapping;
	};

	/**
	 * Drags an integer through the same mappings a scalar uses, rounded to a whole value.
	 */
	class FIntTransformer final : public TPropertyTransformer<UObject, int64>
	{
	public:
		FIntTransformer(UE::Editor::DataStorage::RowHandle InRow, const FVisualizerIntPropertyRef& InProperty, const FVisualizerDragMapping& InMapping)
			: TPropertyTransformer<UObject, int64>(InRow)
			, Property(InProperty)
			, Mapping(InMapping)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return Property->TransactionLabel;
		}

	private:
		virtual bool CanBeginEdit(UObject& Object) const override
		{
			if (!Property->Read || !Property->Write || !Property->GetMinValue || !Property->GetMaxValue)
			{
				return false;
			}

			return !Property->IsResolved || Property->IsResolved(Object);
		}

		virtual int64 ReadValue(UObject& Object) const override
		{
			return Property->Read(Object).Get(Property->ValueWhenUnset);
		}

		/** Rounding is the whole of the step: the drag runs continuously and lands on the nearest value. */
		virtual int64 MapOffsetToValue(UObject& Object, const int64& InInitialValue, const FVector& LocalOffset) const override
		{
			return FMath::RoundToInt64(MapDragToValue(Mapping, static_cast<double>(InInitialValue), LocalOffset));
		}

		virtual void WriteValue(UObject& Object, const int64& Value, EPropertyWritePhase Phase) const override
		{
			const int64 MinValue = Property->GetMinValue(Object);
			const int64 MaxValue = Property->GetMaxValue(Object);

			// An empty range has no value to write, where Clamp would settle on whichever bound it met first.
			if (MaxValue < MinValue)
			{
				return;
			}

			Property->Write(Object, FMath::Clamp(Value, MinValue, MaxValue), Phase);
		}

		const FVisualizerIntPropertyRef Property;
		const FVisualizerDragMapping Mapping;
	};

	/** Aims a direction by the rotation rings. */
	class FDirectionTransformer final : public TPropertyTransformer<UObject, FVector>
	{
	public:
		FDirectionTransformer(UE::Editor::DataStorage::RowHandle InRow, const FVisualizerDirectionPropertyRef& InProperty)
			: TPropertyTransformer<UObject, FVector>(InRow)
			, Property(InProperty)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return Property->TransactionLabel;
		}

	private:
		virtual bool CanBeginEdit(UObject& Object) const override
		{
			if (!Property->Read || !Property->Write)
			{
				return false;
			}

			return !Property->IsResolved || Property->IsResolved(Object);
		}

		virtual FVector ReadValue(UObject& Object) const override
		{
			const FVector Direction = Property->Read(Object).Get(Property->DefaultDirection);
			return Direction.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Property->DefaultDirection);
		}

		/** A direction has no translation to follow; only the rings aim it. */
		virtual FVector MapOffsetToValue(UObject& Object, const FVector& InInitialValue, const FVector& LocalOffset) const override
		{
			return InInitialValue;
		}

		virtual FVector MapRotationToValue(UObject& Object, const FVector& InInitialValue, const FQuat& LocalRotation) const override
		{
			return LocalRotation.RotateVector(InInitialValue).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, InInitialValue);
		}

		virtual void WriteValue(UObject& Object, const FVector& Value, EPropertyWritePhase Phase) const override
		{
			FVector Direction = Value.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Property->DefaultDirection);
			if (Property->Constrain)
			{
				Direction = Property->Constrain(Object, Direction).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Direction);
			}

			Property->Write(Object, Direction, Phase);

			if (Property->OnWritten)
			{
				Property->OnWritten(Object, Direction, Phase);
			}
		}

		const FVisualizerDirectionPropertyRef Property;
	};

	/** Moves a point by the translate gizmo's offset, scaled to authored units. */
	class FPositionTransformer final : public TPropertyTransformer<UObject, FVector>
	{
	public:
		FPositionTransformer(UE::Editor::DataStorage::RowHandle InRow, const FVisualizerPositionPropertyRef& InProperty)
			: TPropertyTransformer<UObject, FVector>(InRow)
			, Property(InProperty)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return Property->TransactionLabel;
		}

	private:
		virtual bool CanBeginEdit(UObject& Object) const override
		{
			if (!Property->Read || !Property->Write)
			{
				return false;
			}

			return !Property->IsResolved || Property->IsResolved(Object);
		}

		virtual FVector ReadValue(UObject& Object) const override
		{
			return Property->Read(Object).Get(Property->DefaultPosition);
		}

		virtual FVector MapOffsetToValue(UObject& Object, const FVector& InInitialValue, const FVector& LocalOffset) const override
		{
			return InInitialValue + Property->ValuePerUnitOffset * LocalOffset;
		}

		virtual void WriteValue(UObject& Object, const FVector& Value, EPropertyWritePhase Phase) const override
		{
			Property->Write(Object, Value, Phase);

			if (Property->OnWritten)
			{
				Property->OnWritten(Object, Value, Phase);
			}
		}

		const FVisualizerPositionPropertyRef Property;
	};

	/** A click is always a finished edit. Only the properties a drag can also reach carry the phase. */
	bool WriteOnClick(const FVisualizerFlagProperty& Property, UObject& Object, bool bValue)
	{
		return Property.Write(Object, bValue);
	}

	bool WriteOnClick(const FVisualizerIntProperty& Property, UObject& Object, int64 Value)
	{
		return Property.Write(Object, Value, EPropertyWritePhase::Committed);
	}

	/** Everything a distance handle holds but the binding: where it sits, the guide it rides and its caption. */
	FVisualizerHandlePreset MakeDistancePreset(const FVisualizerDistanceHandleParams& Params)
	{
		ensureMsgf(Params.ValuePerUnitOffset != 0.0, TEXT("ValuePerUnitOffset must be non-zero; it divides the value to place the handle."));

		const double Offset = FMath::Max(Params.Value / Params.ValuePerUnitOffset, Params.MinOffsetForPlacement);
		const FVector LocalPosition = Params.AnchorLocal + Offset * Params.OutwardAxisLocal;

		FVisualizerHandlePreset Preset;
		Preset.Placement = FVisualizerHandle
		{
			.LocalPosition = LocalPosition,
			.OutwardAxisLocal = Params.OutwardAxisLocal
		};
		Preset.Guide = MakeVisualizerHandleGuideLine(Params.AnchorLocal, LocalPosition);
		Preset.Glyph.Emplace<FVisualizerHandleGlyphSphere>();
		Preset.ToolTip = Params.Display.ToolTip;
		Preset.Style = Params.Display.Style;

		return Preset;
	}

	FVisualizerDragMapping MakeDistanceDragMapping(const FVisualizerDistanceHandleParams& Params)
	{
		return FVisualizerDragMapping
		{
			.Kind = EVisualizerDragMapping::Distance,
			.OutwardAxisLocal = Params.OutwardAxisLocal,
			.ValuePerUnitOffset = Params.ValuePerUnitOffset
		};
	}

	/**
	 * Advances a click handle's property inside its own transaction, because the tool opens one only for a
	 * drag: its label comes from a transformer, and a click builds none. An unset advance leaves the object
	 * untouched, for a property with nowhere to advance to.
	 */
	template <typename TValue, typename TProperty, typename TAdvance>
	void EditOnClick(
		UE::Editor::DataStorage::RowHandle Row,
		const TProperty& Property,
		TValue ValueWhenUnset,
		TAdvance Advance)
	{
		UObject* Object = ResolveObjectFromRow<UObject>(Row);
		if (Object == nullptr || !Property.Read || !Property.Write)
		{
			return;
		}

		if (Property.IsResolved && !Property.IsResolved(*Object))
		{
			return;
		}

		const TOptional<TValue> NewValue = Advance(*Object, Property.Read(*Object).Get(ValueWhenUnset));
		if (!NewValue.IsSet())
		{
			return;
		}

		FScopedTransaction Transaction(Property.TransactionLabel);
		Object->Modify();

		if (!WriteOnClick(Property, *Object, NewValue.GetValue()))
		{
			Transaction.Cancel();
		}
	}

	void ToggleFlag(UE::Editor::DataStorage::RowHandle Row, const FVisualizerFlagProperty& Property)
	{
		EditOnClick<bool>(Row, Property, Property.bValueWhenUnset,
			[](UObject&, bool bCurrent) { return TOptional<bool>(!bCurrent); });
	}

	void CycleInt(UE::Editor::DataStorage::RowHandle Row, const FVisualizerIntProperty& Property)
	{
		if (!Property.GetMinValue || !Property.GetMaxValue)
		{
			return;
		}

		EditOnClick<int64>(Row, Property, Property.ValueWhenUnset,
			[&Property](UObject& Object, int64 Current) -> TOptional<int64>
			{
				const int64 MinValue = Property.GetMinValue(Object);
				const int64 MaxValue = Property.GetMaxValue(Object);
				if (MaxValue <= MinValue)
				{
					return {};
				}

				// Clamped first, so a value authored outside the range still advances to one inside it.
				return MinValue + (FMath::Clamp(Current, MinValue, MaxValue) - MinValue + 1) % (MaxValue - MinValue + 1);
			});
	}

	void DrawGlyph(
		FPrimitiveDrawInterface& PDI,
		IToolsContextRenderAPI& RenderAPI,
		const FTransform& HandleToWorld,
		const FVisualizerHandle& Placement,
		EVisualizerHandleState State,
		const FVisualizerHandleStyle& Style,
		const FVisualizerHandleGlyphSphere&)
	{
		if (Placement.LocalEndPosition.IsSet())
		{
			return;
		}

		DrawVisualizerHandle(PDI, RenderAPI, HandleToWorld.TransformPosition(Placement.LocalPosition), State, Style);
	}

	void DrawGlyph(
		FPrimitiveDrawInterface&,
		IToolsContextRenderAPI&,
		const FTransform&,
		const FVisualizerHandle&,
		EVisualizerHandleState,
		const FVisualizerHandleStyle&,
		const FVisualizerHandleGlyphNone&)
	{
	}

	void DrawGlyph(
		FPrimitiveDrawInterface& PDI,
		IToolsContextRenderAPI&,
		const FTransform& HandleToWorld,
		const FVisualizerHandle& Placement,
		EVisualizerHandleState,
		const FVisualizerHandleStyle& Style,
		const FVisualizerHandleGlyphArrow& Arrow)
	{
		const FTransform ArrowToWorld = FTransform(FRotationMatrix::MakeFromX(Placement.OutwardAxisLocal).ToQuat(), Placement.LocalPosition) * HandleToWorld;

		DrawDirectionalArrow(
			&PDI,
			ArrowToWorld.ToMatrixNoScale(),
			Style.Color,
			static_cast<float>(Arrow.Length),
			static_cast<float>(Arrow.HeadSize),
			SDPG_Foreground);
	}

	void DrawGlyph(
		FPrimitiveDrawInterface& PDI,
		IToolsContextRenderAPI& RenderAPI,
		const FTransform& HandleToWorld,
		const FVisualizerHandle& Placement,
		EVisualizerHandleState State,
		const FVisualizerHandleStyle& Style,
		const FVisualizerHandleGlyphCustom& Custom)
	{
		if (Custom.Draw)
		{
			Custom.Draw(PDI, RenderAPI, HandleToWorld, Placement, State, Style);
		}
	}

	TSharedPtr<ITransformer> MakeTransformerFor(const FVisualizerNoBinding&)
	{
		return nullptr;
	}

	TSharedPtr<ITransformer> MakeTransformerFor(const FVisualizerScalarBinding& Binding)
	{
		return MakeShared<FScalarTransformer>(Binding.Row, Binding.Property, Binding.Mapping);
	}

	TSharedPtr<ITransformer> MakeTransformerFor(const FVisualizerIntBinding& Binding)
	{
		return MakeShared<FIntTransformer>(Binding.Row, Binding.Property, Binding.Mapping);
	}

	TSharedPtr<ITransformer> MakeTransformerFor(const FVisualizerDirectionBinding& Binding)
	{
		return MakeShared<FDirectionTransformer>(Binding.Row, Binding.Property);
	}

	TSharedPtr<ITransformer> MakeTransformerFor(const FVisualizerPositionBinding& Binding)
	{
		return MakeShared<FPositionTransformer>(Binding.Row, Binding.Property);
	}

	ETransformGizmoSubElements GetSupportedGizmoSubElementsFor(const FVisualizerNoBinding&)
	{
		return ETransformGizmoSubElements::None;
	}

	ETransformGizmoSubElements GetSupportedGizmoSubElementsFor(const FVisualizerScalarBinding&)
	{
		return ETransformGizmoSubElements::None;
	}

	ETransformGizmoSubElements GetSupportedGizmoSubElementsFor(const FVisualizerIntBinding&)
	{
		return ETransformGizmoSubElements::None;
	}

	ETransformGizmoSubElements GetSupportedGizmoSubElementsFor(const FVisualizerDirectionBinding&)
	{
		return ETransformGizmoSubElements::RotateAllAxes;
	}

	ETransformGizmoSubElements GetSupportedGizmoSubElementsFor(const FVisualizerPositionBinding&)
	{
		return ETransformGizmoSubElements::TranslateAllAxes | ETransformGizmoSubElements::TranslateAllPlanes;
	}
}

FVisualizerHandleStyle ResolveVisualizerHandleStyle(EVisualizerHandleState State, const FVisualizerHandleStyleOverride& Override)
{
	FVisualizerHandleStyle Style = GetVisualizerHandleStyle(State);

	switch (State)
	{
	case EVisualizerHandleState::Normal:
		Style.Color = Override.NormalColor.Get(Style.Color);
		break;

	case EVisualizerHandleState::Hovered:
		Style.Color = Override.HoveredColor.Get(Style.Color);
		break;

	case EVisualizerHandleState::Selected:
		Style.Color = Override.SelectedColor.Get(Style.Color);
		break;
	}

	Style.LogicalRadius = Override.LogicalRadius.Get(Style.LogicalRadius);
	Style.HitLogicalRadius = Override.HitLogicalRadius.Get(Style.HitLogicalRadius);
	Style.bDrawSelectionRing = Override.bDrawSelectionRing.Get(Style.bDrawSelectionRing);

	return Style;
}

void DrawVisualizerHandleGlyph(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FTransform& HandleToWorld,
	const FVisualizerHandle& Placement,
	const FVisualizerHandleGlyph& Glyph,
	EVisualizerHandleState State,
	const FVisualizerHandleStyle& Style)
{
	Visit([&](const auto& Shape) { VisualizerHandlePresetsLocals::DrawGlyph(PDI, RenderAPI, HandleToWorld, Placement, State, Style, Shape); }, Glyph);
}

FText FormatVisualizerHandleValue(double Value)
{
	FNumberFormattingOptions Options;
	Options.MinimumFractionalDigits = 1;
	Options.MaximumFractionalDigits = 1;

	return FText::AsNumber(Value, &Options);
}

FVisualizerHandlePreset MakeDistanceHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDistanceHandleParams& Params,
	const FVisualizerScalarPropertyRef& Property)
{
	using namespace VisualizerHandlePresetsLocals;

	FVisualizerHandlePreset Preset = MakeDistancePreset(Params);
	Preset.Binding.Emplace<FVisualizerScalarBinding>(FVisualizerScalarBinding
	{
		.Row = Row,
		.Property = Property,
		.Mapping = MakeDistanceDragMapping(Params)
	});

	return Preset;
}

FVisualizerHandlePreset MakeSteppedDistanceHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDistanceHandleParams& Params,
	const FVisualizerIntPropertyRef& Property)
{
	using namespace VisualizerHandlePresetsLocals;

	FVisualizerHandlePreset Preset = MakeDistancePreset(Params);
	Preset.Binding.Emplace<FVisualizerIntBinding>(FVisualizerIntBinding
	{
		.Row = Row,
		.Property = Property,
		.Mapping = MakeDistanceDragMapping(Params)
	});

	return Preset;
}

FVisualizerHandlePreset MakeAngleHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerAngleHandleParams& Params,
	const FVisualizerScalarPropertyRef& Property)
{
	using namespace VisualizerHandlePresetsLocals;

	const double PlacedAngleDegrees = FMath::Max(Params.AngleDegrees, Params.MinAngleForPlacementDegrees);

	const double PlacedAngle = FMath::DegreesToRadians(PlacedAngleDegrees);
	const FVector Radial = FMath::Cos(PlacedAngle) * Params.SweepFromAxisLocal + FMath::Sin(PlacedAngle) * Params.TowardsAxisLocal;

	const FVisualizerScalarBinding Binding
	{
		.Row = Row,
		.Property = Property,
		.Mapping =
		{
			.Kind = EVisualizerDragMapping::RadialAngle,
			.OutwardAxisLocal = Params.TowardsAxisLocal,
			.Radius = Params.Radius
		}
	};

	FVisualizerHandlePreset Preset;
	Preset.Placement = FVisualizerHandle
	{
		.LocalPosition = Params.AnchorLocal + Params.Radius * Radial,
		.OutwardAxisLocal = Params.TowardsAxisLocal
	};
	// From the handle rather than the near limit, so the guide extends the drawn sector instead of doubling it.
	Preset.Guide = MakeVisualizerHandleGuideArc(
		Params.AnchorLocal,
		Params.SweepFromAxisLocal,
		Params.TowardsAxisLocal,
		Params.Radius,
		FMath::Min(FMath::Max(PlacedAngleDegrees, Params.GuideMinDegrees), Params.GuideMaxDegrees),
		Params.GuideMaxDegrees);
	Preset.Glyph.Emplace<FVisualizerHandleGlyphSphere>();
	Preset.Binding.Emplace<FVisualizerScalarBinding>(Binding);
	Preset.ToolTip = Params.Display.ToolTip;
	Preset.Style = Params.Display.Style;

	return Preset;
}

FVisualizerHandlePreset MakeActionHandle(const FVisualizerActionHandleParams& Params)
{
	using namespace VisualizerHandlePresetsLocals;

	ensureMsgf(Params.OnClicked, TEXT("MakeActionHandle needs OnClicked; without it the handle swallows clicks."));

	FVisualizerHandlePreset Preset;
	Preset.Placement = FVisualizerHandle
	{
		.LocalPosition = Params.LocalPosition,
		.OutwardAxisLocal = Params.OutwardAxisLocal,
		.LocalEndPosition = Params.LocalEndPosition
	};
	Preset.Glyph.Emplace<FVisualizerHandleGlyphSphere>();
	Preset.Interaction = EVisualizerHandleInteraction::Click;
	Preset.OnClicked = Params.OnClicked;
	Preset.ToolTip = Params.Display.ToolTip;
	Preset.Style = Params.Display.Style;

	return Preset;
}

FVisualizerHandlePreset MakeDirectionHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDirectionHandleParams& Params,
	const FVisualizerDirectionPropertyRef& Property)
{
	const FVector Direction = Params.DirectionLocal.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, Property->DefaultDirection);

	FVisualizerHandlePreset Preset;
	Preset.Placement = FVisualizerHandle
	{
		.LocalPosition = Params.AnchorLocal - Params.SpanBehind * Direction,
		.OutwardAxisLocal = Direction,
		.LocalEndPosition = Params.AnchorLocal + Params.SpanAhead * Direction,
		.bConstrainDragToOutwardAxis = false
	};
	Preset.GizmoTarget = Params.Gizmo;
	Preset.Glyph.Emplace<FVisualizerHandleGlyphNone>();
	Preset.Interaction = EVisualizerHandleInteraction::RaiseGizmo;
	Preset.Binding.Emplace<FVisualizerDirectionBinding>(FVisualizerDirectionBinding
	{
		.Row = Row,
		.Property = Property
	});
	Preset.ToolTip = Params.Display.ToolTip;
	Preset.Style = Params.Display.Style;

	const ETransformGizmoSubElements SupportedSubElements = GetSupportedGizmoSubElements(Preset.Binding);
	ensureMsgf(EnumHasAnyFlags(Params.Gizmo.Appearance.SubElements.Get(SupportedSubElements), SupportedSubElements),
		TEXT("MakeDirectionHandle gizmo SubElements share no part with rotation; the handle would take presses without editing."));

	return Preset;
}

FVisualizerHandlePreset MakePositionHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerPositionHandleParams& Params,
	const FVisualizerPositionPropertyRef& Property)
{
	FVisualizerHandlePreset Preset;
	Preset.Placement = FVisualizerHandle
	{
		.LocalPosition = Params.PositionLocal,
		.bConstrainDragToOutwardAxis = false
	};
	Preset.GizmoTarget = FVisualizerGizmoTarget
	{
		.PivotLocal = Params.PositionLocal,
		.Appearance = Params.Gizmo
	};
	Preset.Glyph.Emplace<FVisualizerHandleGlyphSphere>();
	Preset.Interaction = EVisualizerHandleInteraction::RaiseGizmo;
	Preset.Binding.Emplace<FVisualizerPositionBinding>(FVisualizerPositionBinding
	{
		.Row = Row,
		.Property = Property
	});
	Preset.ToolTip = Params.Display.ToolTip;
	Preset.Style = Params.Display.Style;

	const ETransformGizmoSubElements SupportedSubElements = GetSupportedGizmoSubElements(Preset.Binding);
	ensureMsgf(EnumHasAnyFlags(Params.Gizmo.SubElements.Get(SupportedSubElements), SupportedSubElements),
		TEXT("MakePositionHandle gizmo SubElements share no part with translation; the handle would take presses without editing."));

	return Preset;
}

FVisualizerHandlePreset MakeFlagHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerClickHandleParams& Params,
	const FVisualizerFlagPropertyRef& Property)
{
	using namespace VisualizerHandlePresetsLocals;

	return MakeActionHandle(
	{
		.LocalPosition = Params.LocalPosition,
		.LocalEndPosition = Params.LocalEndPosition,
		.OutwardAxisLocal = Params.OutwardAxisLocal,
		.OnClicked = [Row, Property]() { ToggleFlag(Row, *Property); },
		.Display = Params.Display
	});
}

FVisualizerHandlePreset MakeCycleHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerClickHandleParams& Params,
	const FVisualizerIntPropertyRef& Property)
{
	using namespace VisualizerHandlePresetsLocals;

	return MakeActionHandle(
	{
		.LocalPosition = Params.LocalPosition,
		.LocalEndPosition = Params.LocalEndPosition,
		.OutwardAxisLocal = Params.OutwardAxisLocal,
		.OnClicked = [Row, Property]() { CycleInt(Row, *Property); },
		.Display = Params.Display
	});
}

TSharedPtr<ITransformer> MakeTransformerFromBinding(const FVisualizerHandleBinding& Binding)
{
	// An overload per alternative, so a binding added without one fails to compile rather than dragging nothing.
	return Visit([](const auto& Alternative) { return VisualizerHandlePresetsLocals::MakeTransformerFor(Alternative); }, Binding);
}

ETransformGizmoSubElements GetSupportedGizmoSubElements(const FVisualizerHandleBinding& Binding)
{
	// An overload per alternative, so a binding added without one fails to compile rather than raising a gizmo it cannot drive.
	return Visit([](const auto& Alternative) { return VisualizerHandlePresetsLocals::GetSupportedGizmoSubElementsFor(Alternative); }, Binding);
}

} // namespace UE::InteractiveVisualizers
