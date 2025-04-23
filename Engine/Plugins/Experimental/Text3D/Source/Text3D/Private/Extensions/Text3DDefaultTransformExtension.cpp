// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultTransformExtension.h"

#include "Curves/CurveFloat.h"

void UText3DDefaultTransformExtension::SetLocationEnabled(bool bEnabled)
{
	if (bLocationEnabled != bEnabled)
	{
		bLocationEnabled = bEnabled;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetLocationProgress(float Progress)
{
	Progress = FMath::Clamp(Progress, 0.0f, 100.0f);
	if (!FMath::IsNearlyEqual(LocationProgress, Progress))
	{
		LocationProgress = Progress;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetLocationOrder(EText3DCharacterEffectOrder Order)
{
	if (LocationOrder != Order)
	{
		LocationOrder = Order;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetLocationDistance(const FVector& Distance)
{
	if (!(LocationDistance - Distance).IsNearlyZero())
	{
		LocationDistance = Distance;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetLocationEaseCurve(UCurveFloat* InEaseCurve)
{
	if (LocationEaseCurve == InEaseCurve)
	{
		return;
	}

	LocationEaseCurve = InEaseCurve;
	OnTransformOptionsChanged();
}

void UText3DDefaultTransformExtension::SetScaleEnabled(bool bEnabled)
{
	if (bScaleEnabled != bEnabled)
	{
		bScaleEnabled = bEnabled;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetScaleProgress(float Progress)
{
	Progress = FMath::Clamp(Progress, 0.0f, 100.0f);
	if (!FMath::IsNearlyEqual(ScaleProgress, Progress))
	{
		ScaleProgress = Progress;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetScaleOrder(EText3DCharacterEffectOrder Order)
{
	if (ScaleOrder != Order)
	{
		ScaleOrder = Order;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetScaleBegin(const FVector& Value)
{
	if (!(ScaleBegin - Value).IsNearlyZero())
	{
		ScaleBegin = Value;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetScaleEnd(const FVector& Value)
{
	if (!(ScaleEnd - Value).IsNearlyZero())
	{
		ScaleEnd = Value;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetScaleEaseCurve(UCurveFloat* InEaseCurve)
{
	if (ScaleEaseCurve == InEaseCurve)
	{
		return;
	}

	ScaleEaseCurve = InEaseCurve;
	OnTransformOptionsChanged();
}

void UText3DDefaultTransformExtension::SetRotationEnabled(bool bEnabled)
{
	if (bRotationEnabled != bEnabled)
	{
		bRotationEnabled = bEnabled;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetRotationProgress(float Progress)
{
	Progress = FMath::Clamp(Progress, 0.0f, 100.0f);
	if (!FMath::IsNearlyEqual(RotationProgress, Progress))
	{
		RotationProgress = Progress;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetRotationOrder(EText3DCharacterEffectOrder Order)
{
	if (RotationOrder != Order)
	{
		RotationOrder = Order;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetRotationBegin(const FRotator& Value)
{
	if (!(RotationBegin - Value).IsNearlyZero())
	{
		RotationBegin = Value;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetRotationEnd(const FRotator& Value)
{
	if (!(RotationEnd - Value).IsNearlyZero())
	{
		RotationEnd = Value;
		OnTransformOptionsChanged();
	}
}

void UText3DDefaultTransformExtension::SetRotationEaseCurve(UCurveFloat* InEaseCurve)
{
	if (RotationEaseCurve == InEaseCurve)
	{
		return;
	}

	RotationEaseCurve = InEaseCurve;
	OnTransformOptionsChanged();
}

UText3DDefaultTransformExtension::UText3DDefaultTransformExtension()
{
	OnTransformOptionsChanged();
}

#if WITH_EDITOR
void UText3DDefaultTransformExtension::PostEditChangeProperty(FPropertyChangedEvent& InEvent)
{
	Super::PostEditChangeProperty(InEvent);

	static const TSet<FName> PropertyNames =
	{
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, bLocationEnabled),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, LocationProgress),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, LocationOrder),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, LocationDistance),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, LocationEaseCurve),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, bRotationEnabled),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationProgress),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationOrder),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationBegin),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationEnd),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationEnd),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationEaseCurve),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, bScaleEnabled),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleProgress),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleOrder),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleBegin),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleEnd),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleEaseCurve),
	};

	if (PropertyNames.Contains(InEvent.GetMemberPropertyName()))
	{
		OnTransformOptionsChanged();
	}
}
#endif

void UText3DDefaultTransformExtension::OnTransformOptionsChanged()
{
	EText3DRendererFlags Flags = EText3DRendererFlags::Material;
	EnumAddFlags(Flags, EText3DRendererFlags::Layout);
	RequestUpdate(Flags);
}

void UText3DDefaultTransformExtension::ApplyTransform(uint32 InGlyphIndex, uint32 InGlyphCount, FTransform& InGlyphTransform)
{
	InGlyphIndex += 1;
	InGlyphCount += 1;

	if (bLocationEnabled)
	{
		const float Effect = CalculateEffect(InGlyphIndex, InGlyphCount, LocationOrder, LocationProgress, LocationEaseCurve);
		const FVector Location = LocationDistance * Effect;
		InGlyphTransform.AddToTranslation(Location);
	}

	if (bScaleEnabled)
	{
		const float Effect = CalculateEffect(InGlyphIndex, InGlyphCount, ScaleOrder, ScaleProgress, ScaleEaseCurve);
		const FVector Scale = ScaleBegin + ((ScaleEnd - ScaleBegin) * Effect);
		InGlyphTransform.MultiplyScale3D(Scale);
	}

	if (bRotationEnabled)
	{
		const float Effect = CalculateEffect(InGlyphIndex, InGlyphCount, RotationOrder, RotationProgress, RotationEaseCurve);
		const FRotator Rotator = RotationBegin + (RotationEnd - RotationBegin) * Effect;
		InGlyphTransform.ConcatenateRotation(Rotator.Quaternion());
	}
}

int32 UText3DDefaultTransformExtension::GetEffectPosition(int32 Index, int32 Total, EText3DCharacterEffectOrder Order) const
{
	int32 Center = 0.5f * Total - 0.5f;
	switch (Order)
	{
	case EText3DCharacterEffectOrder::FromCenter:
		{
			if (Index > Center)
			{
				Index = Total - Index - 1;
			}

			return Center - Index;
		}

	case EText3DCharacterEffectOrder::ToCenter:
		{
			if (Index > Center)
			{
				return Total - Index - 1;
			}

			return Index;
		}

	case EText3DCharacterEffectOrder::Opposite:
		{
			return Total - Index - 1;
		}
	default: ;
	}

	return Index;
}

float UText3DDefaultTransformExtension::CalculateEffect(int32 InIndex, int32 InTotal, EText3DCharacterEffectOrder InOrder, float InProgress, const UCurveFloat* InEaseCurve) const
{
	const int32 Position = GetEffectPosition(InIndex, InTotal, InOrder);
	const float NormalizedProgress = FMath::Clamp(InProgress * 0.01f, 0.0f, 1.0f);
	const float StaggerAmount = 1.0f / FMath::Max(1, InTotal);
	const float CharacterStart = Position * StaggerAmount;
	const float CharacterProgress = FMath::Clamp((NormalizedProgress - CharacterStart) / (1.0f - CharacterStart), 0.0f, 1.0f);
	float CharacterEased = CharacterProgress;

	if (InEaseCurve)
	{
		float StartTime = 0.0f;
		float EndTime = 0.0f;
		InEaseCurve->FloatCurve.GetTimeRange(StartTime, EndTime);

		const float NormalizedTime = FMath::GetMappedRangeValueClamped(FVector2D(0.f, 1.f), FVector2D(StartTime, EndTime), CharacterProgress);
		CharacterEased = InEaseCurve->FloatCurve.Eval(NormalizedTime);
	}

	return CharacterEased;
}
