// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseClipboardLiteral.h"

#include "Customizations/VerseLiteralClipboard.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"

namespace VerseClipboard
{
	FString MakeVerseVector3Literal(const FVVector3& Vector)
	{
		return VerseLiteralClipboard::MakeVector3Literal(Vector.Left, Vector.Up, Vector.Forward);
	}

	bool TryParseVerseVector3(const FString& Text, FVVector3& OutVector)
	{
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		if (VerseLiteralClipboard::TryParseVector3(Text, Left, Up, Forward))
		{
			OutVector.Left = Left;
			OutVector.Up = Up;
			OutVector.Forward = Forward;
			return true;
		}
		return false;
	}

	FString MakeVerseRotationLiteral(const FVRotation& Rotation)
	{
		const FVVector3 EulerDegrees = VerseSpatialMath::GetDisplayEulerDegrees(Rotation);
		return VerseLiteralClipboard::MakeRotationLiteral(EulerDegrees.Left, EulerDegrees.Up, EulerDegrees.Forward);
	}
}
