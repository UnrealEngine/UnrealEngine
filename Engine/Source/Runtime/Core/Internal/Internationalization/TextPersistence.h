// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextKey.h"
#include "Misc/DateTime.h"
#include "UObject/NameTypes.h"

class FTextHistory;

/**
 * Discriminates the kind of text an FText carries, for structured out-of-engine persistence
 * (e.g. Ness custom bindings).
 *
 * This is a classifier tag, NOT a serialized value: the persistence layer maps it to a per-kind
 * schema and never writes the enumerator itself. It deliberately does not mirror the private
 * ETextHistoryType.
 */
enum class ETextPersistenceKind : uint8
{
	CultureInvariant,
	Localized,
	StringTableEntry,
	NamedFormat,
	OrderedFormat,
	ArgumentFormat,
	AsNumber,
	AsPercent,
	AsCurrency,
	AsDate,
	AsTime,
	AsDateTime,
	Transform,

	Count,
};

/**
 * Lossless decomposition and reconstruction of an FText for structured persistence outside the
 * engine's own FText::SerializeText path.
 *
 * This is a thin friend bridge over FText and the private FTextHistory_* hierarchy: the save-side
 * accessors borrow directly from the live history (no intermediate copies), and the load-side
 * factories rebuild through the public FText factories (which run identity/cache/Rebuild setup) plus
 * FText's private localizable constructor. It owns no mirror structs; the on-disk schema is owned by
 * the persistence layer that calls these.
 *
 * Accessors assume the FText is of the matching kind (as reported by GetKind); calling a
 * kind-specific accessor on a mismatched FText is a programming error.
 */
class FTextPersistence
{
public:
	/** Classify an FText into the kind the persistence layer serializes it as. */
	static CORE_API ETextPersistenceKind GetKind(const FText& Text);

	//~ Save-side accessors (borrow from the live history; no value copies unless noted).

	/** Source string held by the text data; used by CultureInvariant and Localized. */
	static CORE_API const FString& GetSourceString(const FText& Text);
	/** Namespace/key identity for the Localized kind. */
	static CORE_API FTextId GetTextId(const FText& Text);
	/** Flags for the Localized kind, normalized for persistence (in-memory conversion flags stripped). */
	static CORE_API uint32 GetLocalizedFlags(const FText& Text);
	/** Table id and key for the StringTableEntry kind. */
	static CORE_API void GetStringTableIdAndKey(const FText& Text, FName& OutTableId, FTextKey& OutKey);

	/** Format pattern shared by NamedFormat, OrderedFormat and ArgumentFormat. */
	static CORE_API const FTextFormat& GetFormatPattern(const FText& Text);
	/** Named arguments for NamedFormat and ArgumentFormat; the latter is normalized to the named form. */
	static CORE_API FFormatNamedArguments GetFormatArguments(const FText& Text);
	/** OrderedFormat arguments. */
	static CORE_API const FFormatOrderedArguments& GetOrderedArguments(const FText& Text);

	/** Source value for AsNumber, AsPercent and AsCurrency. */
	static CORE_API const FFormatArgumentValue& GetNumericSourceValue(const FText& Text);
	/** Formatting options for the numeric kinds, or nullptr when none were specified. */
	static CORE_API const FNumberFormattingOptions* GetNumericOptions(const FText& Text);
	/** Target culture name for the numeric kinds (empty when culture-agnostic) */
	static CORE_API const FString& GetNumericCultureName(const FText& Text);
	/** Currency code for AsCurrency. */
	static CORE_API const FString& GetCurrencyCode(const FText& Text);

	/** Source date/time for AsDate, AsTime and AsDateTime. */
	static CORE_API FDateTime GetSourceDateTime(const FText& Text);
	/** EDateTimeStyle::Type for AsDate and AsDateTime. */
	static CORE_API int8 GetDateStyle(const FText& Text);
	/** EDateTimeStyle::Type for AsTime and AsDateTime. */
	static CORE_API int8 GetTimeStyle(const FText& Text);
	/** Custom pattern for AsDateTime (only meaningful when DateStyle == Custom). */
	static CORE_API const FString& GetCustomPattern(const FText& Text);
	/** Time zone for AsDate, AsTime and AsDateTime. */
	static CORE_API const FString& GetTimeZone(const FText& Text);
	/** Target culture name for the date/time kinds (empty when culture-agnostic) */
	static CORE_API const FString& GetDateTimeCultureName(const FText& Text);

	/** Source text for Transform. */
	static CORE_API const FText& GetTransformSourceText(const FText& Text);
	/** FTextHistory_Transform::ETransformType for Transform. */
	static CORE_API uint8 GetTransformType(const FText& Text);

	//~ Load-side factories (rebuild via public factories, plus the private localizable ctor).

	static CORE_API FText ConstructCultureInvariant(FString&& String);
	static CORE_API FText ConstructLocalized(FString&& Source, const FTextKey& Namespace, const FTextKey& Key, uint32 Flags);
#if WITH_EDITORONLY_DATA
	static CORE_API FText ConstructLocalizedWithNotes(FString&& Source, const FTextKey& Namespace, const FTextKey& Key, FString&& DevNotes, uint32 Flags);
#endif
	static CORE_API FText ConstructStringTable(FName TableId, const FTextKey& Key);
	static CORE_API FText ConstructNamedFormat(FTextFormat&& Pattern, FFormatNamedArguments&& Arguments);
	static CORE_API FText ConstructOrderedFormat(FTextFormat&& Pattern, FFormatOrderedArguments&& Arguments);
	static CORE_API FText ConstructAsNumber(const FFormatArgumentValue& Value, const FNumberFormattingOptions* Options, const FString& CultureName);
	static CORE_API FText ConstructAsPercent(const FFormatArgumentValue& Value, const FNumberFormattingOptions* Options, const FString& CultureName);
	static CORE_API FText ConstructAsCurrency(const FFormatArgumentValue& Value, const FString& CurrencyCode, const FNumberFormattingOptions* Options, const FString& CultureName);
	static CORE_API FText ConstructAsDate(FDateTime DateTime, int8 DateStyle, const FString& TimeZone, const FString& CultureName);
	static CORE_API FText ConstructAsTime(FDateTime DateTime, int8 TimeStyle, const FString& TimeZone, const FString& CultureName);
	static CORE_API FText ConstructAsDateTime(FDateTime DateTime, int8 DateStyle, int8 TimeStyle, const FString& CustomPattern, const FString& TimeZone, const FString& CultureName);
	static CORE_API FText ConstructTransform(FText&& SourceText, uint8 TransformType);

private:
	/** Access the live history behind an FText (via FText's private text data). */
	static const FTextHistory& GetHistory(const FText& Text);

	/** Numeric source-value dispatch shared by AsNumber/AsPercent/AsCurrency reconstruction. */
	template <typename FactoryType>
	static FText ConstructNumeric(const FFormatArgumentValue& Value, FactoryType&& Factory);

	static FString EmptyString;
};
