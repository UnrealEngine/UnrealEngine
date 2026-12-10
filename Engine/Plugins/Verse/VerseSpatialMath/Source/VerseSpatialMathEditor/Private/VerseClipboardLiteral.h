// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
