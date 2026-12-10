// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA
#include "Misc/Optional.h"

namespace Metasound
{
	/** Units of the existing numeric literal, not a request to convert its value. */
	enum class ENumericUnit : uint8
	{
		Unspecified,
		Hertz,
		Seconds,
		Milliseconds,
		Decibels,
		LinearGain,
		Semitones,
		Degrees,
		Radians,
		Ratio,
		Percent, // Values are already in percent (0 to 100), not normalized (0 to 1).
		Count
	};

	/** Suggested interaction mapping only. This never changes operator behavior. */
	enum class ENumericScale : uint8
	{
		Linear,
		Logarithmic, // Equal ratios have equal spacing. Requires a strictly positive range.
		Power, // Maps a normalized position T to Min + (Max - Min) * Pow(T, Exponent).
		Count
	};

	/** Suggested finite, increasing UI bounds in the literal's units, not execution limits. */
	struct FNumericRange
	{
		double Min = 0.0;
		double Max = 0.0;
	};

	/**
	 * Optional numeric node input annotations. Units can be specified without a range; scaling requires a range to be meaningful.
	 */
	struct FVertexNumericMetadata
	{
		TOptional<FNumericRange> UIRange;
		ENumericUnit Unit = ENumericUnit::Unspecified;
		ENumericScale Scale = ENumericScale::Linear;

		/** Positive, finite exponent, used only with Power scaling. */
		double Exponent = 1.0;
	};

	/** Convenience factories for annotations. No validation or value conversion is performed. */
	namespace NumericUI
	{
		inline FVertexNumericMetadata Range(double InMin, double InMax, ENumericUnit InUnit = ENumericUnit::Unspecified,
			ENumericScale InScale = ENumericScale::Linear, double InExponent = 1.0)
		{
			return { FNumericRange{ InMin, InMax }, InUnit, InScale, InExponent };
		}

		inline FVertexNumericMetadata FrequencyHz(double InMin, double InMax)
		{
			return Range(InMin, InMax, ENumericUnit::Hertz, ENumericScale::Logarithmic);
		}

		inline FVertexNumericMetadata DurationSeconds(double InMin, double InMax,
			ENumericScale InScale = ENumericScale::Linear, double InExponent = 1.0)
		{
			return Range(InMin, InMax, ENumericUnit::Seconds, InScale, InExponent);
		}

		inline FVertexNumericMetadata Decibels(double InMin, double InMax)
		{
			return Range(InMin, InMax, ENumericUnit::Decibels);
		}

		inline FVertexNumericMetadata Semitones(double InMin, double InMax)
		{
			return Range(InMin, InMax, ENumericUnit::Semitones);
		}

		inline FVertexNumericMetadata Ratio(double InMin, double InMax)
		{
			return Range(InMin, InMax, ENumericUnit::Ratio);
		}

		namespace Private
		{
			inline TOptional<FVertexNumericMetadata> Select(const TOptional<FVertexNumericMetadata>& InDeclared)
			{
				return InDeclared;
			}

			// An explicit override replaces the entire annotation; an unset optional clears it.
			inline TOptional<FVertexNumericMetadata> Select(const TOptional<FVertexNumericMetadata>&,
				const TOptional<FVertexNumericMetadata>& InOverride)
			{
				return InOverride;
			}
		}
	}
}
#endif // WITH_EDITORONLY_DATA
