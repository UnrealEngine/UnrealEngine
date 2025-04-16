// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DExtensionBase.h"
#include "Text3DTypes.h"
#include "Text3DTransformExtensionBase.generated.h"

struct FText3DRange
{
	static constexpr uint16 Unbound = std::numeric_limits<uint16>::max();

	FText3DRange() = default;
	explicit FText3DRange(uint16 InStartIndex, uint16 InCount)
		: StartIndex(InStartIndex)
		, Count(InCount)
	{
	}

	bool IsUnbound() const
	{
		return IsStartUnbound() && IsEndUnbound();
	}

	bool IsEndUnbound() const
	{
		return Count == Unbound;
	}

	bool IsStartUnbound() const
	{
		return StartIndex == Unbound;
	}

	bool IsInRange(uint16 InIndex) const
	{
		return IsUnbound()
			|| (IsStartUnbound() && InIndex < Count)
			|| (IsEndUnbound() && InIndex >= StartIndex)
			|| (InIndex >= StartIndex && InIndex <= (StartIndex + Count));
	}

	uint16 StartIndex = Unbound;
	uint16 Count = Unbound;
};

/** Extension that handles transform data for Text3D */
UCLASS(MinimalAPI, Abstract)
class UText3DTransformExtensionBase : public UText3DExtensionBase
{
	GENERATED_BODY()

public:
	UText3DTransformExtensionBase()
		: UText3DExtensionBase(/** Priority */2)
	{}

	virtual FText3DRange GetTargetRange() const
	{
		return FText3DRange();
	}

	virtual void ApplyTransform(uint32 InGlyphIndex, uint32 InGlyphCount, FTransform& InGlyphTransform)
	{
	}
};
