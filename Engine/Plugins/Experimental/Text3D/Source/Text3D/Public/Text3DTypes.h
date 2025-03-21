// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DTypes.generated.h"

UENUM()
enum class EText3DBevelType : uint8
{
	Linear,
	HalfCircle,
	Convex,
	Concave,
	OneStep,
	TwoSteps,
	Engraved
};

enum class EText3DGroupType : uint8
{
	Front = 0,
	Bevel = 1,
	Extrude = 2,
	Back = 3,

	TypeCount = 4
};

UENUM()
enum class EText3DVerticalTextAlignment : uint8
{
	FirstLine		UMETA(DisplayName = "First Line"),
	Top				UMETA(DisplayName = "Top"),
	Center			UMETA(DisplayName = "Center"),
	Bottom			UMETA(DisplayName = "Bottom"),
};

UENUM()
enum class EText3DHorizontalTextAlignment : uint8
{
	Left			UMETA(DisplayName = "Left"),
	Center			UMETA(DisplayName = "Center"),
	Right			UMETA(DisplayName = "Right"),
};

UENUM()
enum class EText3DMaxWidthHandling : uint8
{
	/** Scales the text to meet the max width */
	Scale			UMETA(DisplayName = "Scale"),
	/** First wraps the text (if possible) and then scales to meet the max width */
	WrapAndScale	UMETA(DisplayName = "Wrap and Scale"),
};

UENUM()
enum class EText3DModifyFlags : uint8
{
	None = 0,
	Layout = 1 << 0,
	Geometry = 1 << 1,
	Unfreeze = 1 << 2,

	All = Layout | Geometry | Unfreeze
};
ENUM_CLASS_FLAGS(EText3DModifyFlags)

UENUM()
enum class EText3DCharacterEffectOrder : uint8
{
	Normal			UMETA(DisplayName = "Normal"),
	FromCenter		UMETA(DisplayName = "From Center"),
	ToCenter		UMETA(DisplayName = "To Center"),
	Opposite		UMETA(DisplayName = "Opposite"),
};

struct FText3DWordStatistics
{
	/** Actual range taking into account whitespaces */
	FTextRange ActualRange;

	/** Render range not taking into account whitespaces */
	FTextRange RenderRange;
};

struct FText3DStatistics
{
	TArray<FText3DWordStatistics> Words;
	int32 WhiteSpaces;
};