// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

struct FVVector3;
struct FVRotation;

namespace VerseClipboard
{
	FString MakeVerseVector3Literal(const FVVector3& Vector);

	bool TryParseVerseVector3(const FString& Text, FVVector3& OutVector);

	FString MakeVerseRotationLiteral(const FVRotation& Rotation);
}
