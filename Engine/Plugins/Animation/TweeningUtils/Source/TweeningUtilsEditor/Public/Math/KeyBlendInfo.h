// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CurveDataAbstraction.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"

namespace UE::TweeningUtilsEditor
{
/** Holds information about blending consecutive range of keys; each key has a time (x) and value (y). */
struct FKeyBlendInfo
{
	// Previous and Next are the keys that are before/after the contiguous set of keys, 
	// to get the Previous key for example you use AllKeyPostions[Indices[CurrentIndex -1]]
	double PreviousTime; 
	double PreviousValue; 
	double CurrentTime; 
	double CurrentValue;
	double NextTime;
	double NextValue;
	/** The user specified value based on which to blend. Range is in [-1.0, 1.0]. */
	double BlendValue;
	double FirstValue;
	double LastValue;

	/** All keys, including the ones not being blended. */
	TArray<FKeyPosition> AllKeyPositions;
	/** Indices to AllKeyPositions which are being blended. */
	TArray<int32> Indices;
	/** Index to Indices. Identifies the key that is being blended right now. The blend algorithm moves through Indices by incrementing CurrentIndex. */
	int32 CurrentIndex; 

	explicit FKeyBlendInfo(const TArray<FKeyPosition>& InAllKeyPositions, const TArray<int32>& InIndices) 
		: AllKeyPositions(InAllKeyPositions), Indices(InIndices)
	{}
	
	void SetValues(
		double InPreviousTime, double InPreviousValue, double InCurrentTime, double InCurrentValue,
		double InNextTime, double InNextValue, double InBlendValue, double InFirstValue, double InLastValue,
		int32 InCurrentIndex
		)
	{
		PreviousTime = InPreviousTime;
		PreviousValue = InPreviousValue;
		CurrentTime = InCurrentTime;
		CurrentValue = InCurrentValue;
		NextTime = InNextTime;
		NextValue = InNextValue;
		BlendValue = InBlendValue;
		FirstValue = InFirstValue;
		LastValue = InLastValue;
		CurrentIndex = InCurrentIndex;
	}
};
}
