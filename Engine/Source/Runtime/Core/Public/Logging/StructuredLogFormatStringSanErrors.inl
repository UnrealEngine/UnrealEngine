// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
  This file enables inlining the 'visitation' of possible StructuredLogFormatStringSan errors.
  Inlining is required because, without it, compiler output for malformed format strings would
  not include details of the specific error.
 */

X(UnmatchedOpeningBrace, "Structured log format string has an unmatched '{'. Use '{{' to escape a literal '{'.")
X(UnmatchedClosingBrace, "Structured log format string has an unmatched '}'. Use '}}' to escape a literal '}'.")
X(EmptyField, "Structured log format string has an empty '{}' field reference.")
X(InvalidCharInField, "Structured log field name has an invalid character. Names must match \"[A-Za-z][A-Za-z0-9_]*\".")
X(LeadingUnderscoreInField, "Structured log field name cannot start with '_'. Names must match \"[A-Za-z][A-Za-z0-9_]*\".")
X(LeadingDigitInField, "Structured log field name cannot start with a digit. Names must match \"[A-Za-z][A-Za-z0-9_]*\".")
X(SubObjectPathNotAllowed, "Structured log format string cannot use '/' sub-object paths in UE_LOGFMT.")
X(ArrayIndexNotAllowed, "Structured log format string cannot use '[]' array indexing in UE_LOGFMT.")
X(TooManyFields, "Structured log format string references more fields than the sanitizer can track. Reduce field count or raise the MaxTrackedFields constant in the sanitizer.")
X(FieldNamesTooLong, "Structured log argument field names require more storage than the sanitizer has reserved. Reduce field name length or raise the MaxAvgFieldNameSize constant in the sanitizer.")
X(FieldCountMismatch, "Positional UE_LOGFMT field count does not match the number of arguments supplied.")
X(DuplicateFieldInFormat, "Positional UE_LOGFMT format string references the same field name more than once.")
X(DuplicateArgName, "Named UE_LOGFMT arguments contain a duplicate field name.")
X(MissingArgForField, "Named UE_LOGFMT format string references a field with no matching argument.")
X(MixedNamedAndPositional, "UE_LOGFMT cannot mix named (\"Name\", Value) and positional Value arguments in the same call.")
X(UnpairedFieldName, "Named UE_LOGFMT argument list ends with a field name not followed by a value (likely a stray UE_LOGFMT_FIELD with no value, or a comma in a value expression).")
X(InvalidFormatSpec, "Structured log format specifier is malformed. Expected '{Name:[[fill]align][sign][#][0][width][.precision][L][type]}'.")
X(InvalidFormatSpecFill, "Structured log format specifier fill character must be printable ASCII and cannot be '{' or '}'.")
X(InvalidFormatSpecType, "Structured log format specifier has an unknown presentation type. Expected one of b B c d o x X a A e E f F g G s.")
X(UnterminatedFormatSpec, "Structured log format specifier is missing its closing '}'.")
X(InvalidDynamicSpecField, "Structured log dynamic width/precision must be a plain field reference like '{Name:{Width}.{Precision}f}'; nested fields cannot carry their own specifier.")
X(FormatSpecWithTextModifier, "Structured log localized format strings cannot combine a format specifier with a '|' text modifier on the same field. Remove the specifier or the modifier.")
