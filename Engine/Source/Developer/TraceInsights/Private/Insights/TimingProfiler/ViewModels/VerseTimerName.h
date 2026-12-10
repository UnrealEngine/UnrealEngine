// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "CoreTypes.h"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

/** How the name of a Verse timer is rendered in the Timers view and on the Timing view tracks. */
enum class EVerseTimerNameDisplayMode : uint8
{
	/** The whole decorated name, qualifier included: "(/Path/To/Scope:)Func(:int)". */
	Full,

	/** The executed function with its parameter list: "Func(:int)". */
	FunctionAndSignature,

	/** The executed function alone: "Func". */
	FunctionOnly,
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/** The parts of a fully qualified Verse name, as views into the string it was split from. */
struct FVerseNameParts
{
	/** The scope the name was defined in: "/Path/To/Scope". Never empty. */
	FStringView ScopePath;

	/** The executed function, without its parameter list: "Func". */
	FStringView Function;

	/** The executed function with its parameter list: "Func(:int)". */
	FStringView ShortName;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Splits a fully qualified Verse name such as "(/Path/To/Scope:)Func(:int)" into its parts.
 *
 * @param QualifiedName The decorated name, as traced.
 * @param OutParts Receives views into QualifiedName. Only written when this returns true.
 * @return False unless QualifiedName has a "(<scope>:)" qualifier followed by a name.
 */
bool SplitQualifiedVerseName(FStringView QualifiedName, FVerseNameParts& OutParts);

/**
 * The text to display for a timer named QualifiedName.
 *
 * @return A view into QualifiedName, never a copy. QualifiedName itself when Mode is Full or when
 *         the name carries no qualifier to strip.
 */
FStringView GetVerseTimerDisplayName(FStringView QualifiedName, EVerseTimerNameDisplayMode Mode);

////////////////////////////////////////////////////////////////////////////////////////////////////

/** The token a display mode is written as, in the settings file and on the command line. */
const TCHAR* VerseTimerNameDisplayModeToString(EVerseTimerNameDisplayMode Mode);

/** Reads a display mode token, case-insensitively. Anything unrecognized reads as Full. */
EVerseTimerNameDisplayMode VerseTimerNameDisplayModeFromString(FStringView Value);

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
