// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ComponentVisualizers/VersePropertyAccessors.h"
#include "CoreMinimal.h"
#include "VisualizerHandlePresets.h"

namespace UE::InteractiveVisualizers::Entity
{

/** Bounds a drag. Verse properties declare no range, so these bound the drag rather than the property. */
struct FVerseDragRange
{
	/** Unset leaves that end of the drag unbounded. */
	TOptional<double> MinValue;
	TOptional<double> MaxValue;

	/** Value a drag starts from when an optional property holds none. */
	double ValueWhenUnset = 0.0;

	/** Override when a limit depends on the object's state, as one cone angle depends on the other. */
	TFunction<double(UObject&)> GetMinValue;
	TFunction<double(UObject&)> GetMaxValue;

	/** Set both when the handle measures something other than the property, as a sector measures a half angle. */
	TFunction<double(double)> ToDisplay;
	TFunction<TOptional<double>(double)> FromDisplay;
};

/** VersePropertyName is the verse-side spelling, e.g. TEXT("WheelRadius"). */
ENTITYINTERACTIVEVISUALIZERS_API FVisualizerScalarPropertyRef MakeVerseScalarProperty(
	FStringView VersePropertyName,
	const FVerseDragRange& Range,
	const FText& TransactionLabel);

/**
 * A `vector3` or `?vector3` direction. DefaultDirection is what an optional holding none reads as.
 * Pass Axis for rotation axes, so the sign matches UE's left-handed rotations.
 */
ENTITYINTERACTIVEVISUALIZERS_API FVisualizerDirectionPropertyRef MakeVerseDirectionProperty(
	FStringView VersePropertyName,
	const FVector& DefaultDirection,
	const FText& TransactionLabel,
	EVerseVectorConvention Convention = EVerseVectorConvention::Vector);

/**
 * A `vector3` or `?vector3` point. DefaultPosition is what an optional holding none reads as.
 * ValuePerUnitOffset converts local units to authored ones, e.g. 0.01 for meters.
 */
ENTITYINTERACTIVEVISUALIZERS_API FVisualizerPositionPropertyRef MakeVersePositionProperty(
	FStringView VersePropertyName,
	double ValuePerUnitOffset,
	const FVector& DefaultPosition,
	const FText& TransactionLabel);

/** A `logic` or `?logic` flipped by a click. bValueWhenUnset is what an optional holding none reads as. */
ENTITYINTERACTIVEVISUALIZERS_API FVisualizerFlagPropertyRef MakeVerseFlagProperty(
	FStringView VersePropertyName,
	bool bValueWhenUnset,
	const FText& TransactionLabel);

/**
 * An `int` or `?int` ranged over 0 to ValueCount - 1, which a verse enum's cases are numbered by.
 */
ENTITYINTERACTIVEVISUALIZERS_API FVisualizerIntPropertyRef MakeVerseIntProperty(
	FStringView VersePropertyName,
	int64 ValueCount,
	int64 ValueWhenUnset,
	const FText& TransactionLabel);

} // namespace UE::InteractiveVisualizers::Entity
