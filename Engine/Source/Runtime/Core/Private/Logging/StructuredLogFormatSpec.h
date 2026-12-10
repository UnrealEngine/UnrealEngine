// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Templates/Function.h"

class FCbFieldView;
struct FNumberFormattingOptions;
enum class ECbFieldType : uint8;

namespace UE::Logging::Private
{

/**
 * A format specifier parsed from a field reference like {Name:Spec}.
 *
 * Follows the std::format grammar [[fill]align][sign][#][0][width][.precision][L][type]
 * Types are bBcdoxX (integer), aAeEfFgG (float), and s (string).
 * Width and precision may be dynamic references to other fields, like {Value:{Width}.{Precision}f}.
 * The 'L' flag requests locale-aware digit grouping. See bLocale.
 */
struct FFormatSpec
{
	enum class EAlign : uint8 { Default, Left, Right, Center };
	enum class ESign : uint8 { Minus, Plus, Space };

	/** Field name for dynamic width when non-empty. A view into the format string. */
	FUtf8StringView WidthRef;
	/** Field name for dynamic precision when non-empty. A view into the format string. */
	FUtf8StringView PrecisionRef;
	/** Static width. Valid when bHasWidth and WidthRef is empty. */
	int32 Width = 0;
	/** Static precision. Valid when bHasPrecision and PrecisionRef is empty. */
	int32 Precision = -1;
	/** Character to fill extra space when width is greater than the field. */
	ANSICHAR Fill = ' ';
	/** 0 when absent, otherwise one of bBcdoxXaAeEfFgGs. */
	ANSICHAR Type = 0;
	EAlign Align = EAlign::Default;
	ESign Sign = ESign::Minus;
	bool bAlternate = false;
	bool bZeroPad = false;
	bool bHasWidth = false;
	bool bHasPrecision = false;
	/**
	 * Set by the 'L' flag to request locale-aware digit grouping.
	 *
	 * In the standard (non-localized) renderer this groups the integral digits of decimal integers
	 * and floating-point values using an invariant culture whose grouping separator is always ','.
	 * Non-decimal integer bases, the 'c' character type, and non-numeric values are unaffected.
	 * In localized formatting the flag is ignored because culture-aware grouping is already applied.
	 */
	bool bLocale = false;
};

/**
 * Parses a format specifier from a format string.
 *
 * Tolerant of being invoked on arbitrary text. Nested width/precision references must be plain
 * field paths; empty references and references that carry their own specifier are malformed.
 *
 * @param Format   The specifier text beginning immediately after the ':', e.g. the "5d}" in "{N:5d}".
 * @param OutSpec   The parsed specifier. WidthRef/PrecisionRef are views into Format.
 * @return The offset of the terminating '}' within Format, or INDEX_NONE if the specifier is malformed.
 */
int32 TryParseFormatSpec(FUtf8StringView Format, FFormatSpec& OutSpec);

/**
 * Formats the value of a field using a format specifier.
 *
 * Never fails. Specifier parts that do not apply to the type of the field are ignored, and
 * fill/align/width still apply to the default-formatted value.
 *
 * Effective width and precision are clamped to [0, 1024].
 *
 * @param Out   The formatted field value is appended to this.
 * @param Field   The field value to format.
 * @param Spec   The format specifier the controls formatting.
 * @param DynamicWidth   Caller-resolved value of Spec.WidthRef if non-empty.
 * @param DynamicPrecision   Caller-resolved value of Spec.PrecisionRef if non-empty.
 */
void FormatFieldValueWithSpec(
	FUtf8StringBuilderBase& Out,
	const FCbFieldView& Field,
	const FFormatSpec& Spec,
	int32 DynamicWidth,
	int32 DynamicPrecision);

/** Formats the value of a field with its default formatting. */
void LogFieldValue(FUtf8StringBuilderBase& Out, const FCbFieldView& Field);

enum class ELogFormatDialect : uint8
{
	Standard,
	Localized,
};

/**
 * Copies a format string with every format specifier removed. {Name:Spec} becomes {Name}.
 *
 * Lenient in that malformed field references and specifiers are copied through unchanged.
 * The Standard dialect treats {{ and }} as escapes.
 * The Localized dialect treats `{ and `} and `` as escapes and copies |modifier text through unchanged.
 *
 * @param Out   The format string without specifiers is appended to this.
 * @param Format   The format string to strip specifiers from.
 * @param Dialect   Whether this is a Standard or Localized format string.
 * @param OnField   Invoked for every field reference in the order they occur.
 */
void RewriteFormatWithoutSpecs(
	FUtf8StringBuilderBase& Out,
	FUtf8StringView Format,
	ELogFormatDialect Dialect,
	TFunctionRef<void (FUtf8StringView FieldPath, const FFormatSpec* SpecOrNull)> OnField);

/**
 * Maps a format specifier onto culture-aware number formatting options.
 *
 * @param Spec   Specification to try to map.
 * @param FieldType   Type of the field being formatted. Only integer and float field types may be mapped.
 * @param DynamicWidth   Caller-resolved value of Spec.WidthRef if non-empty.
 * @param DynamicPrecision   Caller-resolved value of Spec.PrecisionRef if non-empty.
 * @param OutOptions   Populated when this returns true and bOutIsNoOp is false.
 * @param bOutIsNoOp   True if the raw numeric field value may be kept.
 * @return True when the specifier is fully representable, or false when it must be pre-formatted.
 */
bool TryMapSpecToNumberFormatting(
	const FFormatSpec& Spec,
	ECbFieldType FieldType,
	int32 DynamicWidth,
	int32 DynamicPrecision,
	FNumberFormattingOptions& OutOptions,
	bool& bOutIsNoOp);

} // UE::Logging::Private
