// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/KeyBlendingFunctions.h"

#include "Math/KeyBlendInfo.h"
#include "Math/Vector2D.h"

namespace UE::TweeningUtilsEditor
{
double Blend_ControlsToTween(const FKeyBlendInfo& InBlendInfo)
{
	// Classic tween will move all to same location, not based on current time at all just blend and values
	const double NormalizedBlendValue = (InBlendInfo.BlendValue + 1.0f) * 0.5f;
	const double Value = InBlendInfo.BeforeBlendRange.Y + (InBlendInfo.AfterBlendRange.Y - InBlendInfo.BeforeBlendRange.Y) * (NormalizedBlendValue);
	return Value;
}

double Blend_PushPull(const FKeyBlendInfo& InBlendInfo)
{
	if (FMath::IsNearlyEqual(InBlendInfo.AfterBlendRange.X, InBlendInfo.BeforeBlendRange.X))
	{
		return InBlendInfo.Current.Y;
	}
	const double T = (InBlendInfo.Current.X - InBlendInfo.BeforeBlendRange.X) / (InBlendInfo.AfterBlendRange.X - InBlendInfo.BeforeBlendRange.X);
	const double ValueAtT = InBlendInfo.BeforeBlendRange.Y + T * (InBlendInfo.AfterBlendRange.Y - InBlendInfo.BeforeBlendRange.Y);
	double NewValue;
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.Current.Y + (-1.0 * InBlendInfo.BlendValue) * (ValueAtT - InBlendInfo.Current.Y);
	}
	else
	{
		const double AmplifyValueAtT = InBlendInfo.Current.Y + (InBlendInfo.Current.Y - ValueAtT);
		NewValue = InBlendInfo.Current.Y + InBlendInfo.BlendValue * (AmplifyValueAtT - InBlendInfo.Current.Y);
	}
	return NewValue;
}

double Blend_Neighbor(const FKeyBlendInfo& InBlendInfo)
{
	double NewValue = InBlendInfo.Current.Y;
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.Current.Y + (-1.0 * InBlendInfo.BlendValue) * (InBlendInfo.BeforeBlendRange.Y - InBlendInfo.Current.Y);
	}
	else
	{
		NewValue = InBlendInfo.Current.Y + InBlendInfo.BlendValue * (InBlendInfo.AfterBlendRange.Y - InBlendInfo.Current.Y);
	}
	return NewValue;
}

double Blend_Relative(const FKeyBlendInfo& InBlendInfo)
{
	double NewValue = InBlendInfo.Current.Y;
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.Current.Y + (-1.0 * InBlendInfo.BlendValue) * (InBlendInfo.BeforeBlendRange.Y - InBlendInfo.FirstBlended.Y);
	}
	else
	{
		NewValue = InBlendInfo.Current.Y + InBlendInfo.BlendValue * (InBlendInfo.AfterBlendRange.Y - InBlendInfo.LastBlended.Y);
	}
	return NewValue;
}

namespace Private::BlendToEase
{ 
static float SCurve(float X, float Slope, float Width, float Height, float XShift, float YShift)
{
	if (X > (XShift + Width))
	{
		return(Height + YShift);
	}
	if (X < XShift)
	{
		return YShift;
	}

	const float Val = Height * (FMath::Pow((X - XShift), Slope) / (FMath::Pow(X - XShift, Slope) + FMath::Pow((Width - (X - XShift)), Slope))) + YShift;
	return Val;
}
}

double Blend_Ease(const FKeyBlendInfo& InBlendInfo)
{
	if (FMath::IsNearlyEqual(InBlendInfo.AfterBlendRange.X, InBlendInfo.BeforeBlendRange.X))
	{
		return InBlendInfo.Current.Y;
	}
	const double Source = InBlendInfo.Current.Y;
	const double FullTimeDiff = InBlendInfo.AfterBlendRange.X - InBlendInfo.BeforeBlendRange.X;
	const double AbsValue = FMath::Abs(InBlendInfo.BlendValue);
	const double X = InBlendInfo.Current.X - InBlendInfo.BeforeBlendRange.X;
	const double Ratio = X / FullTimeDiff;
	double Shift, Delta, Base;
	if (InBlendInfo.BlendValue > 0)
	{
		Shift = -1.0;
		Delta = InBlendInfo.AfterBlendRange.Y - Source;
		Base = Source;
	}
	else
	{
		Shift = 0.0;
		Delta = Source - InBlendInfo.BeforeBlendRange.Y;
		Base = InBlendInfo.BeforeBlendRange.Y;
	}
	const double Slope = 5.0 * AbsValue;
	const double EaseY = Private::BlendToEase::SCurve(Ratio, Slope, 2.0, 2.0, Shift, Shift);
	const double NewValue = Base + (Delta * EaseY);

	return NewValue;
}

double Blend_SmoothRough(const FKeyBlendInfo& InBlendInfo)
{
	const double PrevVal = InBlendInfo.BeforeCurrent.Y;
	const double CurVal = InBlendInfo.Current.Y;
	const double NextVal = InBlendInfo.AfterCurrent.Y;
	const double NewValue = (PrevVal * 0.25 + CurVal * 0.5 + NextVal * 0.25);
	if (InBlendInfo.BlendValue < 0.0)
	{
		return InBlendInfo.Current.Y + (-1.0 * InBlendInfo.BlendValue) * (NewValue - InBlendInfo.Current.Y);
	}
	else
	{
		return InBlendInfo.Current.Y + InBlendInfo.BlendValue * (InBlendInfo.Current.Y - NewValue);
	}
}
}
