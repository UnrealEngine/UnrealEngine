// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationGeneratorConfig.h"

TValueOrError<void, FString> UMetaHumanCalibrationGeneratorConfig::CheckConfigValidity() const
{
	if (BoardPatternHeight == 0)
	{
		return MakeError(TEXT("Checkerboard pattern height is 0"));
	}

	if (BoardPatternWidth == 0)
	{
		return MakeError(TEXT("Checkerboard pattern width is 0"));
	}

	if (FMath::IsNearlyZero(BoardSquareSize))
	{
		return MakeError(TEXT("Checkerboard square size is 0.0"));
	}

	return MakeValue();
}