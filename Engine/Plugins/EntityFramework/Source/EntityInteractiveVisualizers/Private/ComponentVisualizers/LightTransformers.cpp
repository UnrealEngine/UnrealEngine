// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/LightTransformers.h"

#include "ComponentVisualizers/VerseScalarTransformer.h"
#include "LightEntityComponent.h"
#include "RectLightEntityComponent.h"
#include "SpotLightEntityComponent.h"

#define LOCTEXT_NAMESPACE "LightTransformers"

namespace UE::InteractiveVisualizers::Entity
{

namespace LightTransformersLocals
{
	// Verse-side spellings; the mangled UE names are derived from these.
	const TCHAR* const AttenuationRadiusProperty = TEXT("_AttenuationRadius");
	const TCHAR* const OuterConeAngleProperty = TEXT("_OuterConeAngleDegrees");
	const TCHAR* const InnerConeAngleProperty = TEXT("_InnerConeAngleDegrees");
	const TCHAR* const SourceRadiusProperty = TEXT("_SourceRadius");
	const TCHAR* const SourceLengthProperty = TEXT("_SourceLength");
	const TCHAR* const SourceWidthProperty = TEXT("_SourceWidth");
	const TCHAR* const SourceHeightProperty = TEXT("_SourceHeight");
	const TCHAR* const BarnDoorAngleProperty = TEXT("_BarnDoorAngleDegrees");
	const TCHAR* const BarnDoorLengthProperty = TEXT("_BarnDoorLength");

	/** The UIMin/UIMax on ULocalLightComponent::AttenuationRadius; the property has no hard clamp. */
	constexpr double MinDraggableAttenuationRadius = 8.0;
	constexpr double MaxDraggableAttenuationRadius = 16384.0;

	/**
	 * The UIMin/UIMax shared by UPointLightComponent::SourceRadius and SourceLength and by
	 * URectLightComponent::SourceWidth and SourceHeight. All four clamp far higher.
	 */
	constexpr double MinDraggableSourceSize = 0.0;
	constexpr double MaxDraggableSourceSize = 1000.0;

	/** URectLightComponent::SetBarnDoorLength's own floor. */
	constexpr double MinDraggableBarnDoorLength = 0.1;

	/** The verse default, used as a floor so a rectangle dragged to nothing cannot freeze the flap. */
	constexpr double DefaultBarnDoorLength = 20.0;

	/** A handle on a half extent: the drawn shape grows from both sides, so the value moves twice as fast. */
	constexpr double HalfExtentValuePerUnitOffset = 2.0;

	constexpr double RadiusValuePerUnitOffset = 1.0;

	/**
	 * Drags a scalar that measures a distance along the handle's outward axis. The subclass owns the range,
	 * so a limit may depend on the component.
	 */
	template <typename TComponent>
	class TDistanceTransformerBase : public TVerseScalarTransformer<TComponent>
	{
	public:
		TDistanceTransformerBase(
			UE::Editor::DataStorage::RowHandle InRow,
			FStringView VersePropertyName,
			const FVector& InOutwardAxisLocal,
			double InValuePerUnitOffset)
		: TVerseScalarTransformer<TComponent>(InRow, VersePropertyName)
		, OutwardAxisLocal(InOutwardAxisLocal)
		, ValuePerUnitOffset(InValuePerUnitOffset)
		{
		}

	protected:
		virtual double MapOffsetToValue(TComponent& Component, const double& InInitialValue, const FVector& LocalOffset) const override final
		{
			// The axis carries the grabbed handle's sign, so an outward drag grows the value from either end.
			return InInitialValue + ValuePerUnitOffset * FVector::DotProduct(LocalOffset, OutwardAxisLocal);
		}

	private:
		const FVector OutwardAxisLocal;

		const double ValuePerUnitOffset;
	};

	/** A distance property whose range and label are constant, so it needs no class of its own. */
	template <typename TComponent>
	class TDistanceTransformer final : public TDistanceTransformerBase<TComponent>
	{
	public:
		TDistanceTransformer(
			UE::Editor::DataStorage::RowHandle InRow,
			FStringView VersePropertyName,
			const FVector& InOutwardAxisLocal,
			double InValuePerUnitOffset,
			double InMinValue,
			double InMaxValue,
			const FText& InTransactionLabel)
		: TDistanceTransformerBase<TComponent>(InRow, VersePropertyName, InOutwardAxisLocal, InValuePerUnitOffset)
		, MinValue(InMinValue)
		, MaxValue(InMaxValue)
		, TransactionLabel(InTransactionLabel)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override { return TransactionLabel; }
		virtual double GetMinValue(TComponent& Component) const override { return MinValue; }
		virtual double GetMaxValue(TComponent& Component) const override { return MaxValue; }

	private:
		const double MinValue;
		const double MaxValue;

		const FText TransactionLabel;
	};

	/**
	 * Drags an angle by sliding a handle round a circle of fixed radius: Theta = Asin(Sin Theta0 + Offset / Radius).
	 * Well conditioned throughout, unlike the tangent mapping a flat cap would give.
	 */
	template <typename TComponent>
	class TRadialAngleTransformerBase : public TVerseScalarTransformer<TComponent>
	{
	public:
		TRadialAngleTransformerBase(
			UE::Editor::DataStorage::RowHandle InRow,
			FStringView VersePropertyName,
			double InRadius,
			const FVector& InOutwardAxisLocal)
		: TVerseScalarTransformer<TComponent>(InRow, VersePropertyName)
		, Radius(InRadius)
		, OutwardAxisLocal(InOutwardAxisLocal)
		{
		}

	protected:
		virtual double MapOffsetToValue(TComponent& Component, const double& InInitialValue, const FVector& LocalOffset) const override final
		{
			if (Radius <= 0.0)
			{
				return InInitialValue;
			}

			const double RadialOffset = FVector::DotProduct(LocalOffset, OutwardAxisLocal);
			const double InitialRadial = Radius * FMath::Sin(FMath::DegreesToRadians(InInitialValue));

			// Clamped only to keep Asin in domain; the subclass owns the angle limits.
			const double SinAngle = FMath::Clamp((InitialRadial + RadialOffset) / Radius, -1.0, 1.0);

			return FMath::RadiansToDegrees(FMath::Asin(SinAngle));
		}

	private:
		/** Captured at drag start, so the circle the handle rides cannot resize under it. */
		const double Radius;

		const FVector OutwardAxisLocal;
	};

	/** An angle whose range and label are constant. */
	template <typename TComponent>
	class TRadialAngleTransformer final : public TRadialAngleTransformerBase<TComponent>
	{
	public:
		TRadialAngleTransformer(
			UE::Editor::DataStorage::RowHandle InRow,
			FStringView VersePropertyName,
			double InRadius,
			const FVector& InOutwardAxisLocal,
			double InMinValue,
			double InMaxValue,
			const FText& InTransactionLabel)
		: TRadialAngleTransformerBase<TComponent>(InRow, VersePropertyName, InRadius, InOutwardAxisLocal)
		, MinValue(InMinValue)
		, MaxValue(InMaxValue)
		, TransactionLabel(InTransactionLabel)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override { return TransactionLabel; }
		virtual double GetMinValue(TComponent& Component) const override { return MinValue; }
		virtual double GetMaxValue(TComponent& Component) const override { return MaxValue; }

	private:
		const double MinValue;
		const double MaxValue;

		const FText TransactionLabel;
	};

	class FAttenuationRadiusTransformer final : public TDistanceTransformerBase<verse::light_component>
	{
	public:
		explicit FAttenuationRadiusTransformer(UE::Editor::DataStorage::RowHandle InRow)
			: TDistanceTransformerBase<verse::light_component>(InRow, AttenuationRadiusProperty, FVector::XAxisVector, RadiusValuePerUnitOffset)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return LOCTEXT("SetAttenuationRadius", "Set Attenuation Radius");
		}

		virtual double GetMinValue(verse::light_component& Light) const override
		{
			return MinDraggableAttenuationRadius;
		}

		virtual double GetMaxValue(verse::light_component& Light) const override
		{
			return MaxDraggableAttenuationRadius;
		}

		/** Unset means the light falls back to its default reach, not to zero. */
		virtual double GetValueWhenUnset(verse::light_component& Light) const override
		{
			return DefaultAttenuationRadius;
		}
	};

	class FOuterConeAngleTransformer final : public TRadialAngleTransformerBase<verse::spot_light_component>
	{
	public:
		FOuterConeAngleTransformer(UE::Editor::DataStorage::RowHandle InRow, double InConeRadius, const FVector& InOutwardAxisLocal)
			: TRadialAngleTransformerBase<verse::spot_light_component>(InRow, OuterConeAngleProperty,
				InConeRadius, InOutwardAxisLocal)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return LOCTEXT("SetOuterConeAngle", "Set Outer Cone Angle");
		}

		virtual double GetMinValue(verse::spot_light_component& Spot) const override
		{
			return GetMinDraggableOuterConeAngleDegrees(Spot);
		}

		virtual double GetMaxValue(verse::spot_light_component& Spot) const override
		{
			return MaxOuterConeAngleDegrees;
		}
	};

	class FInnerConeAngleTransformer final : public TRadialAngleTransformerBase<verse::spot_light_component>
	{
	public:
		FInnerConeAngleTransformer(UE::Editor::DataStorage::RowHandle InRow, double InConeRadius, const FVector& InOutwardAxisLocal)
			: TRadialAngleTransformerBase<verse::spot_light_component>(InRow, InnerConeAngleProperty,
				InConeRadius, InOutwardAxisLocal)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return LOCTEXT("SetInnerConeAngle", "Set Inner Cone Angle");
		}

		virtual double GetMinValue(verse::spot_light_component& Spot) const override
		{
			return MinInnerConeAngleDegrees;
		}

		virtual double GetMaxValue(verse::spot_light_component& Spot) const override
		{
			return GetMaxDraggableInnerConeAngleDegrees(Spot);
		}
	};

	class FBarnDoorLengthTransformer final : public TDistanceTransformerBase<verse::rect_light_component>
	{
	public:
		FBarnDoorLengthTransformer(UE::Editor::DataStorage::RowHandle InRow, const FVector& InFlapDirectionLocal)
			: TDistanceTransformerBase<verse::rect_light_component>(InRow, BarnDoorLengthProperty, InFlapDirectionLocal, RadiusValuePerUnitOffset)
		{
		}

	protected:
		virtual FText GetTransactionLabel() const override
		{
			return LOCTEXT("SetBarnDoorLength", "Set Barn Door Length");
		}

		virtual double GetMinValue(verse::rect_light_component& Rect) const override
		{
			return MinDraggableBarnDoorLength;
		}

		/** A flap longer than the rectangle it hangs from stops reading as a barn door. */
		virtual double GetMaxValue(verse::rect_light_component& Rect) const override
		{
			const double SourceWidth = Rect.GetSourceWidth(Eaccessor{});
			const double SourceHeight = Rect.GetSourceHeight(Eaccessor{});

			return FMath::Max(DefaultBarnDoorLength, FMath::Max(SourceWidth, SourceHeight));
		}
	};
}

//////////////////////////////////////////////////////////////////////////
// Handle placement

FVector GetRadialHandleOffsetLocal(double AngleDegrees, double Radius, const FVector& OutwardAxisLocal)
{
	const double AngleRadians = FMath::DegreesToRadians(AngleDegrees);

	return Radius * (FMath::Cos(AngleRadians) * FVector::XAxisVector + FMath::Sin(AngleRadians) * OutwardAxisLocal);
}

FVector GetSourceHandleLocal(double Offset, const FVector& OutwardAxisLocal)
{
	return FMath::Max(Offset, MinSourceHandleOffset) * OutwardAxisLocal;
}

FVector GetAttenuationRadiusHandleLocal(double AttenuationRadius)
{
	return AttenuationRadius * FVector::XAxisVector;
}

//////////////////////////////////////////////////////////////////////////
// Cone angles

double GetMinDraggableOuterConeAngleDegrees(verse::spot_light_component& Spot)
{
	return FMath::Max(MinOuterConeAngleDegrees, Spot.GetInnerConeAngleDegrees(Eaccessor{}));
}

double GetMaxDraggableInnerConeAngleDegrees(verse::spot_light_component& Spot)
{
	return FMath::Min(MaxInnerConeAngleDegrees, Spot.GetOuterConeAngleDegrees(Eaccessor{}));
}

FVector GetConeHandleLocal(double ConeAngleDegrees, double ConeRadius, const FVector& OutwardAxisLocal)
{
	return GetRadialHandleOffsetLocal(FMath::Max(ConeAngleDegrees, MinConeHandleAngleDegrees), ConeRadius, OutwardAxisLocal);
}

//////////////////////////////////////////////////////////////////////////
// Transformers

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeAttenuationRadiusTransformer(
	UE::Editor::DataStorage::RowHandle Row)
{
	using namespace LightTransformersLocals;

	return MakeShared<FAttenuationRadiusTransformer>(Row);
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceRadiusTransformer(
	UE::Editor::DataStorage::RowHandle Row, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<TDistanceTransformer<verse::light_component>>(
		Row,
		SourceRadiusProperty,
		OutwardAxisLocal,
		RadiusValuePerUnitOffset,
		MinDraggableSourceSize,
		MaxDraggableSourceSize,
		LOCTEXT("SetSourceRadius", "Set Source Radius"));
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceLengthTransformer(UE::Editor::DataStorage::RowHandle Row, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<TDistanceTransformer<verse::light_component>>(
		Row,
		SourceLengthProperty,
		OutwardAxisLocal,
		HalfExtentValuePerUnitOffset,
		MinDraggableSourceSize,
		MaxDraggableSourceSize,
		LOCTEXT("SetSourceLength", "Set Source Length"));
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceWidthTransformer(UE::Editor::DataStorage::RowHandle Row, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<TDistanceTransformer<verse::light_component>>(
		Row,
		SourceWidthProperty,
		OutwardAxisLocal,
		HalfExtentValuePerUnitOffset,
		MinDraggableSourceSize,
		MaxDraggableSourceSize,
		LOCTEXT("SetSourceWidth", "Set Source Width"));
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceHeightTransformer(UE::Editor::DataStorage::RowHandle Row, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<TDistanceTransformer<verse::light_component>>(
		Row,
		SourceHeightProperty,
		OutwardAxisLocal,
		HalfExtentValuePerUnitOffset,
		MinDraggableSourceSize,
		MaxDraggableSourceSize,
		LOCTEXT("SetSourceHeight", "Set Source Height"));
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeOuterConeAngleTransformer(UE::Editor::DataStorage::RowHandle Row, double ConeRadius, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<FOuterConeAngleTransformer>(Row, ConeRadius, OutwardAxisLocal);
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeInnerConeAngleTransformer(UE::Editor::DataStorage::RowHandle Row, double ConeRadius, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<FInnerConeAngleTransformer>(Row, ConeRadius, OutwardAxisLocal);
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeBarnDoorAngleTransformer(UE::Editor::DataStorage::RowHandle Row, double FlapLength, const FVector& OutwardAxisLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<TRadialAngleTransformer<verse::rect_light_component>>(
		Row,
		BarnDoorAngleProperty,
		FlapLength,
		OutwardAxisLocal,
		MinBarnDoorAngleDegrees,
		MaxBarnDoorAngleDegrees,
		LOCTEXT("SetBarnDoorAngle", "Set Barn Door Angle"));
}

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeBarnDoorLengthTransformer(UE::Editor::DataStorage::RowHandle Row, const FVector& FlapDirectionLocal)
{
	using namespace LightTransformersLocals;

	return MakeShared<FBarnDoorLengthTransformer>(Row, FlapDirectionLocal);
}

} // namespace UE::InteractiveVisualizers::Entity

#undef LOCTEXT_NAMESPACE
