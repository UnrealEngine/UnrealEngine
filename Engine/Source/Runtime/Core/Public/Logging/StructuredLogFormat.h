// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringFwd.h"

#define UE_API CORE_API

class FCbFieldIterator;
class FCbFieldViewIterator;
class FCbWriter;
class FText;

namespace UE { class FLogTemplate; }

namespace UE
{

UE_API FLogTemplate* CreateLogTemplate(const TCHAR* Format);
UE_API FLogTemplate* CreateLogTemplate(const TCHAR* TextNamespace, const TCHAR* TextKey, const TCHAR* Format);
UE_API void DestroyLogTemplate(FLogTemplate* Template);

UE_API void FormatLogTo(FUtf8StringBuilderBase& Out, const FLogTemplate* Template, const FCbFieldViewIterator& Fields);
UE_API void FormatLogTo(FWideStringBuilderBase& Out, const FLogTemplate* Template, const FCbFieldViewIterator& Fields);
UE_API FText FormatLogToText(const FLogTemplate* Template, const FCbFieldViewIterator& Fields);

/**
 * Converts the template and fields into a common format string and compatible fields.
 *
 * The common format string uses '{{' as a literal '{' and uses as a literal '}}'.
 * The common format string contains no format specifiers or format argument modifiers.
 * The common format string uses field names matching [A-Za-z0-9_]+.
 *
 * When a compatible field is an object, it will have a string field named $text containing the formatted value.
 * A compatible field will never be an array.
 *
 * @param OutFormat   Appended with a transformed version of the format from Template.
 * @param OutFields   Must be within an object scope. Appended with a compatible version of Fields.
 * @param Template   Template from which to generate the common format string and its compatible fields.
 * @param Fields   Fields matching Template, to be transformed into fields compatible with the common format string.
 */
UE_API void ConvertToCommonLog(FUtf8StringBuilderBase& OutFormat, FCbWriter& OutFields, const FLogTemplate* Template, const FCbFieldIterator& Fields);

} // UE

#undef UE_API
