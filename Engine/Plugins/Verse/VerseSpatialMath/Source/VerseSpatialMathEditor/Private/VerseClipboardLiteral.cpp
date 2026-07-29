// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseClipboardLiteral.h"

#include "Customizations/VerseLiteralClipboard.h"
#include "Math/Quat.h"
#include "Math/UnrealMathUtility.h"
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
		const FQuat Quaternion = Rotation.Quaternion.GetNormalized();
		const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> EulerRadians = Quaternion.ToLUFEuler();
		return VerseLiteralClipboard::MakeRotationLiteral(FMath::RadiansToDegrees(EulerRadians.Get<0>()), FMath::RadiansToDegrees(EulerRadians.Get<1>()), FMath::RadiansToDegrees(EulerRadians.Get<2>()));
	}
}
