// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultTransformExtension.h"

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

void UText3DDefaultTransformExtension::SetLocationRange(float Range)
{
	Range = FMath::Clamp(Range, 0.0f, 100.0f);
	if (!FMath::IsNearlyEqual(LocationRange, Range))
	{
		LocationRange = Range;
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

void UText3DDefaultTransformExtension::SetScaleRange(float Range)
{
	Range = FMath::Clamp(Range, 0.0f, 100.0f);
	if (!FMath::IsNearlyEqual(ScaleRange, Range))
	{
		ScaleRange = Range;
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

void UText3DDefaultTransformExtension::SetRotationRange(float Range)
{
	Range = FMath::Clamp(Range, 0.0f, 100.0f);
	if (!FMath::IsNearlyEqual(RotationRange, Range))
	{
		RotationRange = Range;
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
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, LocationRange),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, LocationDistance),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, bRotationEnabled),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationProgress),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationOrder),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationRange),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationBegin),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationEnd),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, RotationEnd),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, bScaleEnabled),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleProgress),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleOrder),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleRange),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleBegin),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultTransformExtension, ScaleEnd),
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
	if (bLocationEnabled)
	{
		float Effect = GetEffectValue(InGlyphIndex, InGlyphCount, LocationOrder, LocationProgress, LocationRange);
		FVector Location = LocationDistance * Effect;
		InGlyphTransform.AddToTranslation(Location);
	}

	if (bScaleEnabled)
	{
		float Effect = GetEffectValue(InGlyphIndex, InGlyphCount, ScaleOrder, ScaleProgress, ScaleRange);
		FVector Scale = ScaleBegin + ((ScaleEnd - ScaleBegin) * Effect);
		InGlyphTransform.MultiplyScale3D(Scale);
	}

	if (bRotationEnabled)
	{
		float Effect = GetEffectValue(InGlyphIndex, InGlyphCount, RotationOrder, RotationProgress, RotationRange);
		FRotator Rotator = RotationBegin + (RotationEnd - RotationBegin) * Effect;
		InGlyphTransform.ConcatenateRotation(Rotator.Quaternion());
	}
}

float UText3DDefaultTransformExtension::GetEffectValue(int32 Index, int32 Total, EText3DCharacterEffectOrder Order, float Progress, float Range)
{
	float Effect = 0.0f, Strip = 1.0f;
	GetLineParameters(Range * 0.01f, Order, Total, Effect, Strip);

	int32 Position = GetEffectPosition(Index, Total, Order);
	return FMath::Clamp((Progress * 0.01f - Effect * Position) / Strip, 0.0f, 1.0f);
}

void UText3DDefaultTransformExtension::GetLineParameters(float Range, EText3DCharacterEffectOrder Order, int32 Total, float & EffectOut, float & StripOut)
{
	float Segment = 1.0f / Total;
	EffectOut = (1.0f - Range) / Total;
	StripOut = FMath::Max(Range, Segment);

	if (Order == EText3DCharacterEffectOrder::FromCenter || Order == EText3DCharacterEffectOrder::ToCenter)
	{
		int32 Center = Total / 2.0f - 0.5f;
		EffectOut *= (float)Total / (Center + 1.0f);
	}

	if (FMath::IsNearlyZero(EffectOut))
	{
		EffectOut = 0.01f;
	}
}

int32 UText3DDefaultTransformExtension::GetEffectPosition(int32 Index, int32 Total, EText3DCharacterEffectOrder Order)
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