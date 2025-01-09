// Copyright Epic Games, Inc. All Rights Reserved.

/*
  This file enables inlining the 'visitation' of possible FormatStringSan errors. Inlining is
  required because, without it, compiler output for malformed format strings would not include
  details of the specific error.
 */

X(SNeedsTCHARPtrArg, "'%s' expects `TCHAR*`; use '%hs' for `const char*`.")
X(SNeedsDereferencedFString, "FString should be dereferenced before passing to '%s'.")
X(SNeedsTCharPtrArgButGotTCHAR, "'%s' expects `TCHAR*` but got `TCHAR`. (Is there an extra '*' somewhere?)")
X(HSNeedsCharPtrArg, "'%hs' expects `char*`; use '%s' for `const TCHAR*`, `TEXT(...)`, etc.")
X(IncompleteFormatSpecifierOrUnescapedPercent, "incomplete '%' escape sequence. (to print a percent sign, write '%%'.)")
X(CNeedsTCHARArg, "'%c' expects `TCHAR`. (construct a `TCHAR` from a `char` like this: 'TCHAR(my_char)'.)")
X(PNeedsPointerArg, "'%p' expects a pointer.")
X(FNeedsFloatOrDoubleArg, "'%f' expects `float` or `double`.")
X(CapitalSNeedsCharPtr, "'%S' expects 'char*' (or a `UTF8CHAR*` if enabled).")
X(CapitalSNeedsTCHARPtr, "'%S' expects 'TCHAR*'.")
X(InvalidFormatSpec, "unsupported '%' format specifier. (to print a percent sign, write '%%'.)")
X(NotEnoughArguments, "not enough arguments provided to format string.")
X(DNeedsIntegerArg, "'%d' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(ZNeedsIntegerArg, "'%z' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(ZNeedsIntegerSpec, "'%z' must have a suffix (eg. '%zd', '%zu', etc.)")
X(LNeedsIntegerArg, "'%l[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(HNeedsIntegerArg, "'%h[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(HHNeedsIntegerSpec, "'%hh[ ]' expects integral suffix (eg. '%hhd', '%hhu', etc.)")
X(HHNeedsIntegerArg, "'%hh[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(LLNeedsIntegerSpec, "'%ll[ ]' expects integral suffix (eg. '%hhd', '%hhu', etc.)")
X(LLNeedsIntegerArg, "'%ll[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(I64BadSpec, "'%I' must appear as '%I64' with an integral suffix (eg. '%I64d', '%I64u', etc.)")
X(I64NeedsIntegerArg, "'%I64[ ]' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(DynamicLengthSpecNeedsIntegerArg, "dynamic field width specifier '*' expects integral arg (eg. `char`, `int`, `long`, etc.)")
X(UTF8NeedsStringCastAndS, "Pass UTF8 strings to `StringCast<TCHAR>(MyUTF8String).Get()` and use %s.")
X(UTF8NeedsStringCast, "'%s' expects `TCHAR*`; pass UTF8 strings to `StringCast<TCHAR>(MyUTF8String).Get()` first.")
