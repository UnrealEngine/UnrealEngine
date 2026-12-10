// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Math/MathFwd.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Templates/Tuple.h"

#define UE_API DETAILCUSTOMIZATIONS_API

namespace VerseLiteralClipboard
{
	UE_API FString MakeVector3Literal(double Left, double Up, double Forward);

	UE_API FString MakeRotationLiteral(double Left, double Up, double Forward);

	UE_API bool TryParseVector3(const FString& Text, double& OutLeft, double& OutUp, double& OutForward);

	UE_API bool TryParseRotationDegrees(const FString& Text, double& OutLeft, double& OutUp, double& OutForward);

	UE_API bool ExtractTransformField(const FString& Text, const TCHAR* Marker, FString& OutInner);

	UE_API FString ResolveTransformFieldText(const FString& Text, const TCHAR* Marker);

	template<typename T>
	UE::Math::TVector<T> MakeEngineVectorFromLUF(double Left, double Up, double Forward, bool bFlipY)
	{
		return UE::Math::TVector<T>(static_cast<T>(Forward), static_cast<T>(bFlipY ? -Left : Left), static_cast<T>(Up));
	}

	template<typename T>
	UE::Math::TRotator<T> MakeEngineRotatorFromLUFDegrees(double Left, double Up, double Forward)
	{
		const TTuple<T, T, T> EulerRadians
		{
			static_cast<T>(FMath::DegreesToRadians(Left)),
			static_cast<T>(FMath::DegreesToRadians(Up)),
			static_cast<T>(FMath::DegreesToRadians(Forward))
		};
		return UE::Math::TRotator<T>(UE::Math::TQuat<T>::MakeFromLUFEuler(EulerRadians).GetNormalized());
	}
}

#undef UE_API
