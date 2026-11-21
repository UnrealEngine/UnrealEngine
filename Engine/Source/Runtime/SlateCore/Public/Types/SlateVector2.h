// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector2D.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"

#include "SlateVector2.generated.h"

namespace UE::Slate
{

	/**
	 * CastToVector2f allows supported types to be explicitly coerced to an FVector2f or const FVector2f&
	 * This allows generic programming patterns that must operate on FVector2f given many input types
	 */
	const FVector2f& CastToVector2f(const FVector2f& InValue);
		  FVector2f  CastToVector2f(const FVector2d& InValue);

	/** Temporary aliases for the old deprecation types, removed once all users are renamed to FVector2f */
	using FDeprecateVector2DParameter = FVector2f;
	using FDeprecateVector2DResult = FVector2f;
	using FDeprecateOptionalVector2DParameter = TOptional<FVector2f>;

} // namespace UE::Slate


/**
 * Single-precision 2D vector used for reflected Slate properties that were serialized as FVector2D before Slate moved to FVector2f.
 * It only exists to keep that data loading (it serializes as FVector2f and converts old FVector2D data on load) and to keep
 * the property presented as a Vector2D to Blueprint. In code it behaves exactly as an FVector2f.
 *
 * NOTE: DO NOT USE THIS TYPE IN NEW CODE - USE FVector2f
 */
USTRUCT(BlueprintInternalUseOnly, DisplayName="Vector2D", meta=(HiddenByDefault, ShortTooltip="Vector2D (single-precision)", ToolTip="Vector2D (single-precision)", ScriptDefaultMake, ScriptDefaultBreak, HasNativeMake="/Script/Engine.KismetMathLibrary.MakeVector2D", HasNativeBreak="/Script/Engine.KismetMathLibrary.BreakVector2D"))
struct FDeprecateSlateVector2D : public FVector2f
{
	GENERATED_BODY()

	FDeprecateSlateVector2D() = default;

	/** Construction from another vector */
	FDeprecateSlateVector2D(FVector2f InValue)
		: FVector2f(InValue)
	{
	}

	/** Explicit construction from single-precision component values */
	explicit FDeprecateSlateVector2D(float InX, float InY)
		: FVector2f(InX, InY)
	{
	}

	/** Copy-assignment from another vector */
	FDeprecateSlateVector2D& operator=(const FVector2f& InValue)
	{
		X = InValue.X;
		Y = InValue.Y;
		return *this;
	}

	SLATECORE_API bool Serialize(FStructuredArchive::FSlot Slot);
	SLATECORE_API bool SerializeFromMismatchedTag(const struct FPropertyTag& Tag, FStructuredArchive::FSlot Slot);
};

template<>
struct TStructOpsTypeTraits<FDeprecateSlateVector2D> : public TStructOpsTypeTraitsBase2<FDeprecateSlateVector2D>
{
	enum
	{
		WithStructuredSerializer = true,
		WithNessCompatibleSerializer = true,
		WithStructuredSerializeFromMismatchedTag = true,
	};
};


namespace UE::Slate
{

inline const FVector2f& CastToVector2f(const FVector2f& InValue)
{
	return InValue;
}

inline FVector2f CastToVector2f(const FVector2d& InValue)
{
	const float X = UE_REAL_TO_FLOAT(InValue.X);
	const float Y = UE_REAL_TO_FLOAT(InValue.Y);
	return FVector2f(X, Y);
}

} // namespace UE::Slate
