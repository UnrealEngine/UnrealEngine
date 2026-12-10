// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnScreenInputsStyle.h"

#if !UE_BUILD_SHIPPING

#include "Misc/ConfigCacheIni.h"

namespace OnScreenInputsStylePrivate
{
	constexpr const TCHAR* ConfigSection = TEXT("OnScreenInputs");

	/** Read a float from [OnScreenInputs] into OutValue if present. */
	void ReadFloat(const TCHAR* Key, float& OutValue)
	{
		float Parsed = 0.f;
		if (GConfig && GConfig->GetFloat(ConfigSection, Key, Parsed, GEngineIni))
		{
			OutValue = Parsed;
		}
	}

	/** Read a bool from [OnScreenInputs] into OutValue if present. */
	void ReadBool(const TCHAR* Key, bool& OutValue)
	{
		bool Parsed = false;
		if (GConfig && GConfig->GetBool(ConfigSection, Key, Parsed, GEngineIni))
		{
			OutValue = Parsed;
		}
	}

	/**
	 * Read an FLinearColor from [OnScreenInputs] into OutValue if present. Accepts
	 * any string form InitFromString understands (e.g. "(R=0.1,G=1,B=0.1,A=0.9)").
	 */
	void ReadColor(const TCHAR* Key, FLinearColor& OutValue)
	{
		FString Parsed;
		if (GConfig && GConfig->GetString(ConfigSection, Key, Parsed, GEngineIni) && !Parsed.IsEmpty())
		{
			FLinearColor Candidate;
			if (Candidate.InitFromString(Parsed))
			{
				OutValue = Candidate;
			}
		}
	}

	/**
	 * Read the corner-anchor from [OnScreenInputs] as a case-insensitive string.
	 * Silently keeps the default on unknown values so a typo in the ini can't
	 * misalign the overlay in an unexpected direction.
	 */
	void ReadAnchor(const TCHAR* Key, EOnScreenInputsCorner& OutValue)
	{
		FString Parsed;
		if (!GConfig || !GConfig->GetString(ConfigSection, Key, Parsed, GEngineIni) || Parsed.IsEmpty())
		{
			return;
		}

		if      (Parsed.Equals(TEXT("TopLeft"),     ESearchCase::IgnoreCase)) { OutValue = EOnScreenInputsCorner::TopLeft;     }
		else if (Parsed.Equals(TEXT("TopRight"),    ESearchCase::IgnoreCase)) { OutValue = EOnScreenInputsCorner::TopRight;    }
		else if (Parsed.Equals(TEXT("BottomLeft"),  ESearchCase::IgnoreCase)) { OutValue = EOnScreenInputsCorner::BottomLeft;  }
		else if (Parsed.Equals(TEXT("BottomRight"), ESearchCase::IgnoreCase)) { OutValue = EOnScreenInputsCorner::BottomRight; }
	}
}

using namespace OnScreenInputsStylePrivate;

void FOnScreenInputsStyle::ReloadFromConfig()
{
	*this = FOnScreenInputsStyle();

	ReadFloat(TEXT("OverlayWidth"),   OverlayWidth);
	ReadFloat(TEXT("OverlayHeight"),  OverlayHeight);
	ReadFloat(TEXT("CornerPadding"),  CornerPadding);
	ReadFloat(TEXT("LineThickness"),  LineThickness);
	ReadFloat(TEXT("TrailDuration"),  TrailDuration);
	ReadFloat(TEXT("KeyboardLingerDuration"), KeyboardLingerDuration);
	ReadFloat(TEXT("MouseColumnWidth"), MouseColumnWidth);

	ReadAnchor(TEXT("Anchor"), Anchor);

	// Post-parse validation.
	//
	// Every downstream consumer of a duration divides by it (Age/MaxAge for
	// the stick trail fade; Elapsed/LingerSec for the keycap fade) and every
	// consumer of a size hands it to Slate layout.  We need to defend against
	// three kinds of hostile ini values: <=0, NaN, and +/-Inf. Float values only, not colors.
	//
	// FMath::Max only handles the <=0 case: it's implemented as
	//   (B < A) ? A : B
	// which returns NaN unchanged (all NaN comparisons are false) and treats
	// +Inf as already-maximal.  So we clamp non-finite inputs to the default
	// first (via FGenericPlatformMath::IsFinite), THEN clamp to the minimum.
	// After this block every consumer can rely on the values being finite
	// and >= their documented minimums.
	auto SanitizeFloat = [](float Value, const float MinAllowed, const float DefaultOnNonFinite) -> float
	{
		if (!FGenericPlatformMath::IsFinite(Value))
		{
			Value = DefaultOnNonFinite;
		}
		return FMath::Max(MinAllowed, Value);
	};

	constexpr float MinDurationSec = 0.0001f;
	TrailDuration          = SanitizeFloat(TrailDuration,          MinDurationSec, ONSCREENINPUTS_DEFAULT_TRAIL_DURATION);
	KeyboardLingerDuration = SanitizeFloat(KeyboardLingerDuration, MinDurationSec, ONSCREENINPUTS_DEFAULT_KEYBOARD_LINGER);

	// Sizing / thickness / padding all sanitized against non-finite ini values
	// too.  The per-value minimum below is the smallest still-useful setting for
	// each — note CornerPadding's minimum is 0 (not >0), because a zero padding
	// is a valid configuration (overlay hugs the viewport corner exactly).
	OverlayWidth      = SanitizeFloat(OverlayWidth,     1.0f, ONSCREENINPUTS_DEFAULT_OVERLAY_WIDTH);
	OverlayHeight     = SanitizeFloat(OverlayHeight,    1.0f, ONSCREENINPUTS_DEFAULT_OVERLAY_HEIGHT);
	MouseColumnWidth  = SanitizeFloat(MouseColumnWidth, 1.0f, ONSCREENINPUTS_DEFAULT_MOUSE_COLUMN_WIDTH);
	LineThickness     = SanitizeFloat(LineThickness,    0.1f, ONSCREENINPUTS_DEFAULT_LINE_THICKNESS);
	CornerPadding     = SanitizeFloat(CornerPadding,    0.f,  ONSCREENINPUTS_DEFAULT_CORNER_PADDING);

	ReadBool(TEXT("bShowBackground"), bShowBackground);

	ReadColor(TEXT("OutlineColor"),     OutlineColor);
	ReadColor(TEXT("PressedColor"),     PressedColor);
	ReadColor(TEXT("AnalogFillColor"),  AnalogFillColor);
	ReadColor(TEXT("TrailColor"),       TrailColor);
	ReadColor(TEXT("BackgroundColor"),  BackgroundColor);
}

const FOnScreenInputsStyle& FOnScreenInputsStyle::Get()
{
	// Lazily loaded from config on FIRST access only — the function-local static
	// initializer runs exactly once for the process lifetime, and this accessor
	// returns const, so consumers cannot re-invoke ReloadFromConfig() on the
	// singleton from outside.  Changing an ini value requires a process restart,
	// which matches the contract documented on the header's Get() declaration.
	static FOnScreenInputsStyle Instance = []()
	{
		FOnScreenInputsStyle Style;
		Style.ReloadFromConfig();
		return Style;
	}();
	return Instance;
}

#endif // !UE_BUILD_SHIPPING
