// Copyright Epic Games, Inc. All Rights Reserved.

/*
  This file enables inlining the 'visitation' of possible FormatStringSan errors. Inlining is
  required because, without it, compiler output for malformed format strings would not include
  details of the specific error.
 */

#if !defined(UE_FORMAT_STRING_ERROR_BEGIN) || !defined(UE_FORMAT_STRING_ERROR_END) || !defined(UE_FORMAT_STRING_ERROR_CASE)

extern int WRONG_USE_OF_FORMAT_STRING_SAN_ERRORS_H();
auto X = WRONG_USE_OF_FORMAT_STRING_SAN_ERRORS_H();

#else

#define CASE UE_FORMAT_STRING_ERROR_CASE

UE_FORMAT_STRING_ERROR_BEGIN
  CASE(StatusSNeedsTCHARPtrArg, "'%s' expects `TCHAR*`; use '%hs' for `const char*`.");
  CASE(StatusSNeedsDereferencedFString, "FString should be dereferenced before passing to '%s'.");
  CASE(StatusSNeedsTCharPtrArgButGotTCHAR, "'%s' expects `TCHAR*` but got `TCHAR`. (Is there an extra '*' somewhere?)");
  CASE(StatusHSNeedsCharPtrArg, "'%hs' expects `char*`; use '%s' for `const TCHAR*`, `TEXT(...)`, etc.");
  CASE(StatusIncompleteFormatSpecifierOrUnescapedPercent,
       "incomplete '%' escape sequence. (to print a percent sign, write '%%'.)");
  CASE(StatusCNeedsTCHARArg,
       "'%c' expects `TCHAR`. (construct a `TCHAR` from a `char` like this: 'TCHAR(my_char)'.)");
  CASE(StatusPNeedsPointerArg, "'%p' expects a pointer.");
  CASE(StatusFNeedsFloatOrDoubleArg, "'%f' expects `float` or `double`.");
  CASE(StatusCapitalSNeedsCharPtr, "'%S' expects 'char*' (or a `UTF8CHAR*` if enabled).");
  CASE(StatusCapitalSNeedsTCHARPtr, "'%S' expects 'TCHAR*'.");
  CASE(StatusInvalidFormatSpec, "unsupported '%' format specifier. (to print a percent sign, write '%%'.)");
  CASE(StatusNotEnoughArguments, "not enough arguments provided to format string.");
  CASE(StatusDNeedsIntegerArg, "'%d' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusZNeedsIntegerArg, "'%z' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusZNeedsIntegerSpec, "'%z' must have a suffix (eg. '%zd', '%zu', etc.)");
  CASE(StatusLNeedsIntegerArg, "'%l[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusHNeedsIntegerArg, "'%h[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusHHNeedsIntegerSpec, "'%hh[ ]' expects integral suffix (eg. '%hhd', '%hhu', etc.)");
  CASE(StatusHHNeedsIntegerArg, "'%hh[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusLLNeedsIntegerSpec, "'%ll[ ]' expects integral suffix (eg. '%hhd', '%hhu', etc.)");
  CASE(StatusLLNeedsIntegerArg, "'%ll[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusI64BadSpec, "'%I' must appear as '%I64' with an integral suffix (eg. '%I64d', '%I64u', etc.)");
  CASE(StatusI64NeedsIntegerArg, "'%I64[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusDynamicLengthSpecNeedsIntegerArg,
       "dynamic field width specifier '*' expects integral arg (eg. `char`, `int`, `long`, etc.)");
  CASE(StatusUTF8NeedsStringCastAndS, "Pass UTF8 strings to `StringCast<TCHAR>(MyUTF8String).Get()` and use %s.");
  CASE(StatusUTF8NeedsStringCast, "'%s' expects `TCHAR*`; pass UTF8 strings to `StringCast<TCHAR>(MyUTF8String).Get()` first.");
UE_FORMAT_STRING_ERROR_END

#undef CASE

#endif
