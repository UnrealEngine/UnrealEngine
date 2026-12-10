// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Logging/StructuredLogFormatStringSan.h"

#include "Logging/StructuredLog.h"
#include "String/StringLiteral.h"
#include "TestHarness.h"

#if UE_VALIDATE_FORMAT_STRINGS

namespace UE::Logging::Private::FmtSan::Test
{

/**
 * UE_CHECK_LOGFMT_ERR(Err, Format, FormatType, Args...)
 *
 * Probes the validator without triggering its static_assert chain.
 * Yields a constexpr bool that is true when the validator would classify (Format, Args...) as Err.
 * Use this with STATIC_CHECK to exercise every status code at compile time.
 *
 * Pass EStatus::Ok as Err to assert that a call would compile cleanly.
 */
#define UE_CHECK_LOGFMT_ERR(Err, Format, FormatType, ...) \
	(TValidateLogFmt<TStringLiteral{Format}, FormatType, decltype(CaptureArgTypes(__VA_ARGS__))>::Validate() == (Err))

/** A named field with the given literal name. Mirrors UE_PRIVATE_LOGFMT_NAMED_FIELD. */
template <TStringLiteral Lit>
inline constexpr TLogFieldName<Lit> Named{};

TEST_CASE("Core::Logging::StructuredLogFormatStringSan", "[Core][Logging][StructuredLog][SmokeFilter]")
{
	constexpr EFormatType Standard = EFormatType::Standard;
	constexpr EFormatType Localized = EFormatType::Localized;

	// -------------------------------------------------------------------------
	// Ok: Parser + Classification
	// -------------------------------------------------------------------------
	SECTION("Ok — Plain Text and Escapes")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "plain text, no fields", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "literal {{ and }} braces", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "trailing escape: }}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "leading escape: {{", Standard));
	}

	SECTION("Ok — Positional")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A}", Standard, 42));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A} {B}", Standard, 1, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A} {B} {C}", Standard, 1, 2, 3));
		// A field name may be a single character.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{X}", Standard, 1));
		// Mid-name digits, underscores, and mixed case.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{Count123}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{Foo_Bar}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, UTF8TEXT("{x_Y_z}"), Standard, 1));
	}

	SECTION("Ok — Named")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A}",     Standard, Named<"A">, 42));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A} {B}", Standard, Named<"A">, 1, Named<"B">, 2));
		// Order of named args is irrelevant.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A} {B}", Standard, Named<"B">, 2, Named<"A">, 1));
		// Extra named args (not referenced by the format) are allowed.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A}",     Standard, Named<"A">, 1, Named<"Extra">, 2));
		// Format references the same name twice which is ok in named mode.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, UTF8TEXT("{A} {A}"), Standard, Named<"A">, 1));
	}

	// -------------------------------------------------------------------------
	// Parse Errors: Ill-Formed Format Strings
	// -------------------------------------------------------------------------
	SECTION("Parse Error — UnmatchedOpeningBrace")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedOpeningBrace, "trailing {", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedOpeningBrace, "trailing {Name", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedOpeningBrace, "{", Standard));
	}

	SECTION("Parse Error — UnmatchedClosingBrace")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedClosingBrace, "}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedClosingBrace, "stray }", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedClosingBrace, "{A}}", Standard, 1));
	}

	SECTION("Parse Error — EmptyField")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::EmptyField, "{}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::EmptyField, "leading {}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::EmptyField, "{} trailing", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::EmptyField, "{A} and {}", Standard, 1));
	}

	SECTION("Parse Error — InvalidCharInField")
	{
		// Space inside a field name terminates the name and is rejected.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidCharInField, "{Name with space}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidCharInField, "{Name@host}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidCharInField, "{Name-Dashed}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidCharInField, "{Name.Dotted}", Standard));
	}

	SECTION("Parse Error — LeadingUnderscoreInField")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingUnderscoreInField, "{_Foo}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingUnderscoreInField, "{_}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingUnderscoreInField, "{__Double}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingUnderscoreInField, "{A}", Standard, Named<"A">, 1, Named<"_B">, 2));
		// Underscores after the first character are fine.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{X_}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{X__Y}", Standard, 1));
	}

	SECTION("Parse Error — LeadingDigitInField")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{0}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{1} then {0}", Standard, 1, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{9Lives}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{0}", Localized, Named<"0">, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{A}", Standard, Named<"A">, 1, Named<"2">, 2));
		// Digits after the first character are fine.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{X0}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{X0Y1}", Standard, 1));
	}

	SECTION("Parse Error — SubObjectPathNotAllowed")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::SubObjectPathNotAllowed, "{Obj/Field}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::SubObjectPathNotAllowed, "{A/B/C}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::SubObjectPathNotAllowed, "Hello {Obj/Field}!", Standard));
	}

	SECTION("Parse Error — ArrayIndexNotAllowed")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::ArrayIndexNotAllowed, "{Arr[0]}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::ArrayIndexNotAllowed, "{Arr[123]}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::ArrayIndexNotAllowed, "{X[}", Standard));
	}

	// MaxTrackedFields is 32 today. 33 distinct field references must trigger TooManyFields.
	SECTION("Parse Error — TooManyFields")
	{
		constexpr const ANSICHAR Format33Fields[] =
			"{F00}{F01}{F02}{F03}{F04}{F05}{F06}{F07}"
			"{F08}{F09}{F10}{F11}{F12}{F13}{F14}{F15}"
			"{F16}{F17}{F18}{F19}{F20}{F21}{F22}{F23}"
			"{F24}{F25}{F26}{F27}{F28}{F29}{F30}{F31}"
			"{F32}";
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::TooManyFields, Format33Fields, Standard));
	}

	// MaxTrackedFields (32) * MaxAvgFieldNameSize (64) = 2048 today.
	// ceil(2048 / 70) = 30 fields with 70+ character names should trigger FieldNamesTooLong without TooManyFields.
	SECTION("Parse Error - FieldNamesTooLong")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldNamesTooLong, "no field references", Standard,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000000">, 0x00,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000001">, 0x01,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000002">, 0x02,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000003">, 0x03,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000004">, 0x04,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000005">, 0x05,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000006">, 0x06,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000007">, 0x07,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000008">, 0x08,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000009">, 0x09,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000000a">, 0x0a,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000000b">, 0x0b,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000000c">, 0x0c,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000000d">, 0x0d,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000000e">, 0x0e,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000000f">, 0x0f,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000010">, 0x10,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000011">, 0x11,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000012">, 0x12,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000013">, 0x13,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000014">, 0x14,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000015">, 0x15,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000016">, 0x16,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000017">, 0x17,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000018">, 0x18,
			Named<"Format0000000000000000000000000000000000000000000000000000000000000000000019">, 0x19,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000001a">, 0x1a,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000001b">, 0x1b,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000001c">, 0x1c,
			Named<"Format000000000000000000000000000000000000000000000000000000000000000000001d">, 0x1d));
	}

	// -------------------------------------------------------------------------
	// Classification Errors
	// -------------------------------------------------------------------------
	SECTION("Classification — FieldCountMismatch (Positional)")
	{
		// 1 format field vs 0 args.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A}", Standard));
		// 0 format fields vs 1 arg.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "no fields", Standard, 1));
		// 2 format fields vs 1 arg.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A} {B}", Standard, 1));
		// 1 format field vs 2 args.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A}", Standard, 1, 2));
	}

	SECTION("Classification — DuplicateFieldInFormat (Positional Only)")
	{
		// Positional: format must reference each named slot at most once.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateFieldInFormat, "{X} {X}", Standard, 1, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateFieldInFormat, "{A} {B} {A}", Standard, 1, 2, 3));
		// Adjacent repeats also caught.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateFieldInFormat, "{X}{X}", Standard, 1, 2));
	}

	SECTION("Classification — DuplicateArgName (Named Only)")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateArgName, "{A}", Standard, Named<"A">, 1, Named<"A">, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateArgName, "{A} {B}", Standard, Named<"A">, 1, Named<"B">, 2, Named<"A">, 3));
	}

	SECTION("Classification — MissingArgForField (Named)")
	{
		// Named mode: every format-referenced name must appear among the args.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MissingArgForField, "{Missing}", Standard, Named<"Other">, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MissingArgForField, "{A} {Missing}", Standard, Named<"A">, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MissingArgForField, "{A} {B}", Standard, Named<"A">, 1));
	}

	SECTION("Classification — MixedNamedAndPositional")
	{
		// One named arg followed by a positional value.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MixedNamedAndPositional, "{A} {B}", Standard, Named<"A">, 1, 2));
		// Positional followed by named.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MixedNamedAndPositional, "{A} {B}", Standard, 1, Named<"B">, 2));
	}

	SECTION("Classification — UnpairedFieldName")
	{
		// A TLogFieldName at the tail of the arg pack with nothing after it.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnpairedFieldName, "{A}", Standard, Named<"A">));
		// First arg is a valid (Name, Value) pair; second is a dangling name.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnpairedFieldName, "{A} {B}", Standard, Named<"A">, 1, Named<"B">));
		// Two TLogFieldName in a row at the tail -- the first has no paired value.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnpairedFieldName, "{A} {B}", Standard, Named<"A">, Named<"B">));
		// Two TLogFieldName in a row in the middle -- the first has no paired value.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnpairedFieldName, "{A} {B}", Standard, Named<"A">, Named<"B">, 2));
		// Three TLogFieldName in a row -- the first has no paired value.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnpairedFieldName, "{A} {B} {C}", Standard, Named<"A">, Named<"B">, Named<"C">, 3));
	}

	// -------------------------------------------------------------------------
	// Localized dialect
	// -------------------------------------------------------------------------
	SECTION("Localized — Ok")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "", Localized));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "plain text", Localized));
		// Backtick escapes literal `, {, }.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "`{Foo`}", Localized));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "``backtick", Localized));
		// Field references work the same as the standard dialect.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{Name}", Localized, Named<"Name">, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "Loading `{`} {File}", Localized, Named<"File">, 1));
	}

	SECTION("Localized — Invalid Escapes: {{ and }}")
	{
		// `{{` opens a field whose first char is '{', which is not in the valid name set.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidCharInField, "{{Foo}}", Localized));
		// A bare `}` outside a field reference is unmatched.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnmatchedClosingBrace, "}}", Localized));
	}

	SECTION("Localized — Classification")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A}", Localized));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MissingArgForField, "{A}", Localized, Named<"B">, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MixedNamedAndPositional, "{A} {B}", Localized, Named<"A">, 1, 2));
	}

	// -------------------------------------------------------------------------
	// Format Specifiers
	// -------------------------------------------------------------------------
	SECTION("Ok — Format Spec Presentation Types")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:b}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:B}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:c}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:d}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:o}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:x}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:X}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:a}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:A}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:e}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:E}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:f}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:F}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:g}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:G}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:s}", Standard, "str"));
	}

	SECTION("Ok — Format Spec Fill, Align, Sign, Alternate, Zero")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:<10}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:>10}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:^10}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:*^10}", Standard, 1));
		// '0' and ' ' are ordinary fill characters when followed by an align character.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:0^5}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A: >5}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:->5}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:+d}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:-d}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A: d}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:#x}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:08d}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:#010x}", Standard, 1));
	}

	SECTION("Ok — Format Spec Width and Precision")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.3f}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.0f}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:10.3f}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.5}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.5s}", Standard, "str"));
		// An empty spec after the ':' is valid.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.2f} {B:#x}", Standard, 1.0, 2));
	}

	SECTION("Ok — Format Spec Dynamic Width and Precision")
	{
		// Nested width/precision references consume one positional argument each, in textual order.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}f}", Standard, 1.0, 10));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}.{P}f}", Standard, 1.0, 10, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.{P}f}", Standard, 1.0, 2));
		// Named arguments may arrive in any order.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}.{P}f}", Standard, Named<"A">, 1.0, Named<"W">, 10, Named<"P">, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}.{P}f}", Standard, Named<"P">, 2, Named<"A">, 1.0, Named<"W">, 10));
		// Named mode allows re-referencing a field used for dynamic width.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}f} {W}", Standard, Named<"A">, 1.0, Named<"W">, 10));
	}

	SECTION("Ok — Format Spec Locale")
	{
		// The 'L' flag is accepted after precision and before the type, in both dialects.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:L}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:Ld}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.2Lf}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:10Lx}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:#010Ld}", Standard, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}.{P}Lf}", Standard, 1.0, 10, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:Ld}", Localized, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.2Lf}", Localized, 1.0));
	}

	SECTION("Format Spec — Positional Binding")
	{
		// Nested references consume arguments: too few args for outer + nested.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A:{W}f}", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A:{W}.{P}f}", Standard, 1.0, 10));
		// A spec without nested references consumes only the outer argument.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FieldCountMismatch, "{A:.2f}", Standard, 1.0, 2));
		// Nested references participate in positional duplicate checks.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateFieldInFormat, "{A:{A}d}", Standard, 1, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::DuplicateFieldInFormat, "{A:{W}f} {W}", Standard, 1.0, 10, 3));
		// Named mode requires an argument for every nested reference.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::MissingArgForField, "{A:{W}f}", Standard, Named<"A">, 1.0));
	}

	SECTION("Parse Error — InvalidFormatSpecType")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecType, "{A:q}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecType, "{A:10z}", Standard));
	}

	SECTION("Parse Error — InvalidFormatSpecFill")
	{
		// '{' cannot be a fill character.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecFill, "{A:{<5}", Standard));
		// Non-printable fill characters are rejected.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecFill, "{A:\x01<5}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecFill, "{A:\x7F<5}", Standard));
	}

	SECTION("Parse Error — UnterminatedFormatSpec")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnterminatedFormatSpec, "{A:", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnterminatedFormatSpec, "{A:.2", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnterminatedFormatSpec, "{A:{W", Standard));
	}

	SECTION("Parse Error — InvalidFormatSpec")
	{
		// A width cannot start with '0'; the first '0' is the zero-pad flag.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpec, "{A:00d}", Standard));
		// '.' must be followed by digits or a nested field reference.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpec, "{A:.}", Standard));
		// At most one sign character.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpec, "{A:++d}", Standard));
	}

	SECTION("Parse Error — Misplaced Locale Flag")
	{
		// 'L' must precede the type; trailing 'L' after a type is an extra character.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpec, "{A:fL}", Standard));
		// A second 'L' or any non-type char in the type position is an invalid type.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecType, "{A:LL}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecType, "{A:Lq}", Standard));
	}

	SECTION("Parse Error — InvalidDynamicSpecField")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidDynamicSpecField, "{A:{W:>3}f}", Standard));
	}

	SECTION("Parse Error — Nested Field Name Rules")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingUnderscoreInField, "{A:{_W}f}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{A:{1}f}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::LeadingDigitInField, "{A:.{2}f}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::EmptyField, "{A:{}f}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::SubObjectPathNotAllowed, "{A:{W/X}f}", Standard));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::ArrayIndexNotAllowed, "{A:{W[0]}f}", Standard));
	}

	SECTION("Localized — Format Specs")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:.2f}", Localized, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:#06x}", Localized, 1));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:*^10s}", Localized, "str"));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}.{P}f}", Localized, 1.0, 10, 2));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{A:{W}f}", Localized, Named<"A">, 1.0, Named<"W">, 10));
		// Specs parse identically next to backtick escapes.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "`{{Pct:.1f}`}", Localized, 1.0));
		// A field without a spec may still be followed by a text modifier.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{N}|plural(one=x,other=y)", Localized, 1));
		// Spec parse errors are reported in the localized dialect too.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::UnterminatedFormatSpec, "{A:", Localized));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::InvalidFormatSpecType, "{A:q}", Localized));
	}

	SECTION("Localized — FormatSpecWithTextModifier")
	{
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::FormatSpecWithTextModifier, "{N:.2f}|plural(one=x,other=y)", Localized));
		// The standard dialect treats '|' as literal text.
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{N:.2f}|plural(one=x,other=y)", Standard, 1.0));
		STATIC_CHECK(UE_CHECK_LOGFMT_ERR(EStatus::Ok, "{N:.2f}|text", Standard, 1.0));
	}
}

} // UE::Logging::Private::FmtSan::Test

#endif // UE_VALIDATE_FORMAT_STRINGS
#endif // WITH_LOW_LEVEL_TESTS
