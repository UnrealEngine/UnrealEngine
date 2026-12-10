// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Curves/RealCurve.h"
#include "Curves/RichCurve.h"

/** The tokens of the curve keys: Unreal enum value names without their prefix. */
namespace UE::USDCurves::Tokens
{
	/** The token of a value, or nullptr for a value without one. */
	const char* ToToken(ERichCurveTangentMode Mode);
	const char* ToToken(ERichCurveTangentWeightMode Mode);
	const char* ToToken(ERichCurveInterpMode Mode);
	const char* ToToken(ERichCurveExtrapolation Extrapolation);

	/** Reads a token into Out; false for null or an unknown token, which leaves Out alone. */
	bool FromToken(const char* Token, ERichCurveTangentMode& OutMode);
	bool FromToken(const char* Token, ERichCurveTangentWeightMode& OutMode);
	bool FromToken(const char* Token, ERichCurveInterpMode& OutMode);
	bool FromToken(const char* Token, ERichCurveExtrapolation& OutExtrapolation);
}
