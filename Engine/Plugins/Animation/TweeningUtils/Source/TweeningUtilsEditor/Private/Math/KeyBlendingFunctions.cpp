// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/KeyBlendingFunctions.h"

#include "Math/KeyBlendInfo.h"

namespace UE::TweeningUtilsEditor
{
double Blend_ControlsToTween(const FKeyBlendInfo& InBlendInfo)
{
	// Classic tween will move all to same location, not based on current time at all just blend and values
	const double NormalizedBlendValue = (InBlendInfo.BlendValue + 1.0f) * 0.5f;
	const double Value = InBlendInfo.PreviousValue + (InBlendInfo.NextValue - InBlendInfo.PreviousValue) * (NormalizedBlendValue);
	return Value;
}

double Blend_PushPull(const FKeyBlendInfo& InBlendInfo)
{
	if (FMath::IsNearlyEqual(InBlendInfo.NextTime, InBlendInfo.PreviousTime))
	{
		return InBlendInfo.CurrentValue;
	}
	const double T = (InBlendInfo.CurrentTime - InBlendInfo.PreviousTime) / (InBlendInfo.NextTime - InBlendInfo.PreviousTime);
	const double ValueAtT = InBlendInfo.PreviousValue + T * (InBlendInfo.NextValue - InBlendInfo.PreviousValue);
	double NewValue;
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.CurrentValue + (-1.0 * InBlendInfo.BlendValue) * (ValueAtT - InBlendInfo.CurrentValue);
	}
	else
	{
		const double AmplifyValueAtT = InBlendInfo.CurrentValue + (InBlendInfo.CurrentValue - ValueAtT);
		NewValue = InBlendInfo.CurrentValue + InBlendInfo.BlendValue * (AmplifyValueAtT - InBlendInfo.CurrentValue);
	}
	return NewValue;
}

double Blend_Neighbor(const FKeyBlendInfo& InBlendInfo)
{
	double NewValue = InBlendInfo.CurrentValue;
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.CurrentValue + (-1.0 * InBlendInfo.BlendValue) * (InBlendInfo.PreviousValue - InBlendInfo.CurrentValue);
	}
	else
	{
		NewValue = InBlendInfo.CurrentValue + InBlendInfo.BlendValue * (InBlendInfo.NextValue - InBlendInfo.CurrentValue);
	}
	return NewValue;
}

double Blend_Relative(const FKeyBlendInfo& InBlendInfo)
{
	double NewValue = InBlendInfo.CurrentValue;
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.CurrentValue + (-1.0 * InBlendInfo.BlendValue) * (InBlendInfo.PreviousValue - InBlendInfo.FirstValue);
	}
	else
	{
		NewValue = InBlendInfo.CurrentValue + InBlendInfo.BlendValue * (InBlendInfo.NextValue - InBlendInfo.LastValue);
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
	if (FMath::IsNearlyEqual(InBlendInfo.NextTime, InBlendInfo.PreviousTime))
	{
		return InBlendInfo.CurrentValue;
	}
	const double Source = InBlendInfo.CurrentValue;
	const double FullTimeDiff = InBlendInfo.NextTime - InBlendInfo.PreviousTime;
	const double AbsValue = FMath::Abs(InBlendInfo.BlendValue);
	const double X = InBlendInfo.CurrentTime - InBlendInfo.PreviousTime;
	const double Ratio = X / FullTimeDiff;
	double Shift, Delta, Base;
	if (InBlendInfo.BlendValue > 0)
	{
		Shift = -1.0;
		Delta = InBlendInfo.NextValue - Source;
		Base = Source;
	}
	else
	{
		Shift = 0.0;
		Delta = Source - InBlendInfo.PreviousValue;
		Base = InBlendInfo.PreviousValue;
	}
	const double Slope = 5.0 * AbsValue;
	const double EaseY = Private::BlendToEase::SCurve(Ratio, Slope, 2.0, 2.0, Shift, Shift);
	const double NewValue = Base + (Delta * EaseY);

	return NewValue;
}

double Blend_SmoothRough(const FKeyBlendInfo& InBlendInfo)
{
	double PrevVal = InBlendInfo.CurrentIndex > 0 ? InBlendInfo.AllKeyPositions[InBlendInfo.Indices[InBlendInfo.CurrentIndex - 1]].OutputValue : InBlendInfo.PreviousValue;
	double CurVal = InBlendInfo.CurrentValue;
	double NextVal = InBlendInfo.CurrentIndex < InBlendInfo.Indices.Num() - 1 ? InBlendInfo.AllKeyPositions[InBlendInfo.Indices[InBlendInfo.CurrentIndex + 1]].OutputValue : InBlendInfo.NextValue;
	double NewValue = (PrevVal * 0.25 + CurVal * 0.5 + NextVal * 0.25);
	if (InBlendInfo.BlendValue < 0.0)
	{
		NewValue = InBlendInfo.CurrentValue + (-1.0 * InBlendInfo.BlendValue) * (NewValue - InBlendInfo.CurrentValue);
	}
	else
	{
		NewValue = InBlendInfo.CurrentValue + InBlendInfo.BlendValue * (InBlendInfo.CurrentValue - NewValue);
	}
	return NewValue;
}
}
