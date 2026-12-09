// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "USDCurvesTokens.h"

#include "Misc/CString.h"

namespace UE::USDCurves::Tokens
{
	namespace TokensPrivate
	{
		template<typename EnumType>
		struct TEnumToken
		{
			EnumType Value;
			const char* Token;
		};

		const TEnumToken<ERichCurveTangentMode> TangentModeTokens[] = {
			{ RCTM_Auto, "Auto" }, { RCTM_SmartAuto, "SmartAuto" }, { RCTM_User, "User" }, { RCTM_Break, "Break" }, { RCTM_None, "None" } };
		const TEnumToken<ERichCurveTangentWeightMode> WeightModeTokens[] = {
			{ RCTWM_WeightedNone, "None" }, { RCTWM_WeightedArrive, "Arrive" }, { RCTWM_WeightedLeave, "Leave" }, { RCTWM_WeightedBoth, "Both" } };
		const TEnumToken<ERichCurveInterpMode> InterpModeTokens[] = {
			{ RCIM_Linear, "Linear" }, { RCIM_Constant, "Constant" }, { RCIM_Cubic, "Cubic" }, { RCIM_None, "None" } };
		const TEnumToken<ERichCurveExtrapolation> ExtrapolationTokens[] = {
			{ RCCE_Cycle, "Cycle" }, { RCCE_CycleWithOffset, "CycleWithOffset" }, { RCCE_Oscillate, "Oscillate" }, { RCCE_Linear, "Linear" },
			{ RCCE_Constant, "Constant" }, { RCCE_None, "None" } };

		template<typename EnumType, SIZE_T Num>
		const char* FindToken(const TEnumToken<EnumType> (&Tokens)[Num], EnumType Value)
		{
			for (const TEnumToken<EnumType>& Entry : Tokens)
			{
				if (Entry.Value == Value)
				{
					return Entry.Token;
				}
			}
			return nullptr;
		}

		template<typename EnumType, SIZE_T Num>
		bool FindValue(const TEnumToken<EnumType> (&Tokens)[Num], const char* Token, EnumType& OutValue)
		{
			if (!Token)
			{
				return false;
			}
			for (const TEnumToken<EnumType>& Entry : Tokens)
			{
				if (FCStringAnsi::Strcmp(Entry.Token, Token) == 0)
				{
					OutValue = Entry.Value;
					return true;
				}
			}
			return false;
		}
	}

	const char* ToToken(ERichCurveTangentMode Mode)
	{
		return TokensPrivate::FindToken(TokensPrivate::TangentModeTokens, Mode);
	}

	const char* ToToken(ERichCurveTangentWeightMode Mode)
	{
		return TokensPrivate::FindToken(TokensPrivate::WeightModeTokens, Mode);
	}

	const char* ToToken(ERichCurveInterpMode Mode)
	{
		return TokensPrivate::FindToken(TokensPrivate::InterpModeTokens, Mode);
	}

	const char* ToToken(ERichCurveExtrapolation Extrapolation)
	{
		return TokensPrivate::FindToken(TokensPrivate::ExtrapolationTokens, Extrapolation);
	}

	bool FromToken(const char* Token, ERichCurveTangentMode& OutMode)
	{
		return TokensPrivate::FindValue(TokensPrivate::TangentModeTokens, Token, OutMode);
	}

	bool FromToken(const char* Token, ERichCurveTangentWeightMode& OutMode)
	{
		return TokensPrivate::FindValue(TokensPrivate::WeightModeTokens, Token, OutMode);
	}

	bool FromToken(const char* Token, ERichCurveInterpMode& OutMode)
	{
		return TokensPrivate::FindValue(TokensPrivate::InterpModeTokens, Token, OutMode);
	}

	bool FromToken(const char* Token, ERichCurveExtrapolation& OutExtrapolation)
	{
		return TokensPrivate::FindValue(TokensPrivate::ExtrapolationTokens, Token, OutExtrapolation);
	}
}
