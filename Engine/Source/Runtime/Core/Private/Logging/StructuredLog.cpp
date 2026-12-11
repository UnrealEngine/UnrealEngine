// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Logging/StructuredLog.h"

#include "Algo/Accumulate.h"
#include "Algo/AllOf.h"
#include "Algo/Find.h"
#include "Algo/NoneOf.h"
#include "Async/Mutex.h"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/TransactionallySafeMutex.h"
#include "Async/UniqueLock.h"
#include "AutoRTFM.h"
#include "Containers/AnsiString.h"
#include "Containers/CompactSet.h"
#include "Containers/SparseArray.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformMallocCrash.h"
#include "HAL/PlatformMath.h"
#include "HAL/PlatformTime.h"
#include "Hash/xxhash.h"
#include "Internationalization/Text.h"
#include "Logging/LogSuppressionInterface.h"
#include "Logging/LogTrace.h"
#include "Logging/StructuredLogFormat.h"
#include "Logging/StructuredLogFormatSpec.h"
#include "Misc/AsciiSet.h"
#include "Misc/DateTime.h"
#include "Misc/FeedbackContext.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryValue.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/VarInt.h"
#include "Stats/Stats.h"
#include "String/LexFromString.h"
#include "String/Numeric.h"
#include "String/Split.h"
#include "Templates/Function.h"
#include "Templates/UniqueObj.h"
#include <cstdarg>

#if WITH_EDITORONLY_DATA || WITH_TESTS
#include "HAL/PlatformTLS.h"
#include "Logging/LogFilterScope.h"
#endif

CSV_DEFINE_CATEGORY(FMsgLogf, true);

AUTORTFM_DISABLE void StaticFailDebug (const TCHAR* Error, const ANSICHAR* File, int32 Line, void* ProgramCounter, const UTF8CHAR* Message);
AUTORTFM_DISABLE void StaticFailDebugV(const TCHAR* Error, const ANSICHAR* File, int32 Line, void* ProgramCounter, const UTF8CHAR* DescriptionFormat, va_list DescriptionArgs);

namespace UE::Logging::Private
{

// Experimental feature to prepend log context to the log message during formatting.
CORE_API bool GPrependLogContextToLogMessage = false;

static constexpr ANSICHAR GFieldPathDelimiter = '/';
static constexpr FAsciiSet GFieldPathOperators = "/[]";
static constexpr FAsciiSet GValidLogFieldName("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_");
static constexpr FAsciiSet GValidLogFieldPath = GValidLogFieldName | GFieldPathOperators;

static constexpr FAnsiStringView GLogContextsFieldName = ANSITEXTVIEW("$Contexts");

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

struct FLogTemplateOp
{
	enum EOpCode : int32 { OpEnd, OpSkip, OpText, OpName, OpPath, OpSpec, OpIndex, OpLocalized, OpCount };

	static constexpr int32 ValueShift = 3;
	static_assert(OpCount <= (1 << ValueShift));

	EOpCode Code = OpEnd;
	int32 Value = 0;

	inline int32 GetSkipSize() const
	{
		return Code == OpIndex || Code == OpLocalized ? 0 : Value;
	}

	static inline FLogTemplateOp Load(const uint8*& Data);
	static inline uint32 SaveSize(const FLogTemplateOp& Op) { return MeasureVarUInt(Encode(Op)); }
	static inline void Save(const FLogTemplateOp& Op, uint8*& Data);
	static constexpr uint64 Encode(const FLogTemplateOp& Op) { return uint64(Op.Code) | (uint64(Op.Value) << ValueShift); }
	static constexpr FLogTemplateOp Decode(uint64 Value) { return {EOpCode(Value & ((1 << ValueShift) - 1)), int32(Value >> ValueShift)}; }
};

static_assert(FLogTemplateOp::Decode(FLogTemplateOp::Encode({.Value = 123})).Value == 123);
static_assert(FLogTemplateOp::Decode(FLogTemplateOp::Encode({.Value = -123})).Value == -123);

inline FLogTemplateOp FLogTemplateOp::Load(const uint8*& Data)
{
	uint32 ByteCount = 0;
	ON_SCOPE_EXIT { Data += ByteCount; };
	return Decode(ReadVarUInt(Data, ByteCount));
}

inline void FLogTemplateOp::Save(const FLogTemplateOp& Op, uint8*& Data)
{
	Data += WriteVarUInt(Encode(Op), Data);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void AddFieldValue(FFormatNamedArguments& Out, FUtf8StringView FieldPath, const FCbFieldView& Field)
{
	FString FieldName(FieldPath);

	switch (FCbValue Accessor = Field.GetValue(); Accessor.GetType())
	{
	case ECbFieldType::IntegerPositive:
		Out.Emplace(MoveTemp(FieldName), Accessor.AsIntegerPositive());
		return;
	case ECbFieldType::IntegerNegative:
		Out.Emplace(MoveTemp(FieldName), Accessor.AsIntegerNegative());
		return;
	case ECbFieldType::Float32:
		Out.Emplace(MoveTemp(FieldName), Accessor.AsFloat32());
		return;
	case ECbFieldType::Float64:
		Out.Emplace(MoveTemp(FieldName), Accessor.AsFloat64());
		return;
	default:
		break;
	}

	// Handle anything that falls through as text.
	TUtf8StringBuilder<128> Text;
	LogFieldValue(Text, Field);
	Out.Emplace(MoveTemp(FieldName), FText::FromString(FString(Text)));
}

class FFieldFinder
{
public:
	inline FFieldFinder(const UTF8CHAR* InFormat, const FCbFieldViewIterator& InFields)
		: Format(InFormat)
		, Fields(InFields)
	{
	}

	FCbFieldView Find(FUtf8StringView Name, int32 IndexHint = -1)
	{
		if (IndexHint >= 0)
		{
			for (; Index < IndexHint && It; ++Index, ++It)
			{
			}
			if (IndexHint < Index)
			{
				It = Fields;
				for (Index = 0; Index < IndexHint && It; ++Index, ++It);
			}
			if (IndexHint == Index && Name.Equals(It.GetName()))
			{
				return It;
			}
		}
		const int32 PrevIndex = Index;
		for (; It; ++Index, ++It)
		{
			if (Name.Equals(It.GetName()))
			{
				return It;
			}
		}
		It = Fields;
		for (Index = 0; Index < PrevIndex && It; ++Index, ++It)
		{
			if (Name.Equals(It.GetName()))
			{
				return It;
			}
		}
		return FCbFieldView();
	}

	FCbFieldView FindChecked(FUtf8StringView Name, int32 IndexHint = -1)
	{
		FCbFieldView Field = Find(Name, IndexHint);
		checkf(Field, TEXT("Log format requires field '%s' which was not provided. [[%hs]]"), *WriteToString<32>(Name), Format);
		return Field;
	}

	FCbFieldView FindByPathChecked(FUtf8StringView Path, int32 IndexHint = -1)
	{
		FUtf8StringView Name = Path;
		FUtf8StringView IndexDigits;
		bool bMore = String::SplitFirstChar(Path, UTF8CHAR(GFieldPathDelimiter), Name, Path);
		bool bArray = Name.EndsWith(']') && String::SplitLastChar(Name, UTF8CHAR('['), Name, IndexDigits);
		FCbFieldView Field = FindChecked(Name, IndexHint);
		for (;;)
		{
			if (UNLIKELY(bArray))
			{
				IndexDigits.RemoveSuffix(1);
				checkf(String::IsNumericOnlyDigits(IndexDigits), TEXT("Log format has non-numeric array index '%s'. [[%hs]]"),
					*WriteToString<32>(IndexDigits), Format);
				FCbArrayView Array = Field.AsArrayView();
				checkf(!Field.HasError(), TEXT("Log format requires field '%s' but the corresponding field is not an array. [[%hs]]"),
					*WriteToString<32>(Name, '[', IndexDigits, ']'), Format);
				int32 ArrayIndex = 0;
				LexFromString(ArrayIndex, IndexDigits);
				checkf(ArrayIndex < Array.Num(), TEXT("Log format requires item at index %d in array '%s' but the array only contains %lld items. [[%hs]]"),
					ArrayIndex, *WriteToString<32>(Name), Array.Num(), Format);
				for (FCbFieldView ArrayIt : Array)
				{
					if (ArrayIndex-- == 0)
					{
						Field = ArrayIt;
						break;
					}
				}
			}

			if (!bMore)
			{
				break;
			}

			Name = Path;
			bMore = String::SplitFirstChar(Path, UTF8CHAR(GFieldPathDelimiter), Name, Path);
			bArray = Name.EndsWith(']') && String::SplitLastChar(Name, UTF8CHAR('['), Name, IndexDigits);
			Field = Field.AsObjectView().FindView(Name);
			checkf(Field, TEXT("Log format requires field '%s' which was not provided. [[%hs]]"), *WriteToString<32>(Path), Format);
		}
		return Field;
	}

private:
	const UTF8CHAR* Format;
	const FCbFieldViewIterator Fields;
	FCbFieldViewIterator It{Fields};
	int32 Index{0};
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** Validates a dynamic width/precision field reference at template creation time. Nothing is stored for the reference. */
static void ValidateSpecFieldRef(
	const FUtf8StringView Ref,
	const UTF8CHAR* Format,
	const bool bValidatePresence,
	const FLogField* Fields,
	const int32 FieldCount,
	int32& FieldSearchIndex)
{
	if (Ref.IsEmpty())
	{
		return;
	}

	checkf(!FAsciiSet::HasAny(Ref, GFieldPathOperators),
		TEXT("Log format has a sub-object reference (%c or []) in a dynamic width or precision field, which is not supported. [[%hs]]"),
		GFieldPathDelimiter, Format);

	if (bValidatePresence)
	{
		bool bFoundField = false;
		for (int32 SearchCount = FieldCount; SearchCount > 0; --SearchCount)
		{
			FieldSearchIndex = (FieldSearchIndex + 1) % FieldCount;
			if (Ref.Equals(Fields[FieldSearchIndex].Name))
			{
				bFoundField = true;
				break;
			}
		}
		checkf(bFoundField, TEXT("Log format requires field '%s' which was not provided. [[%hs]]"),
			*WriteToString<32>(Ref), Format);
	}
}

/** Resolves a dynamic width/precision field reference at format time. Missing, non-integer, and negative values are absent. */
static int32 ResolveDynamicSpecRef(FFieldFinder& FieldFinder, const FUtf8StringView Ref)
{
	if (Ref.IsEmpty())
	{
		return -1;
	}
	FCbFieldView Field = FieldFinder.Find(Ref);
	const int64 Value = Field.AsInt64();
	if (Field.HasError() || Value < 0)
	{
		return -1;
	}
	return int32(FPlatformMath::Min<int64>(Value, MAX_int32));
}

/**
 * Formats the value of a field using the format specifier in its field reference.
 *
 * SpecText is the specifier that follows the ':' in a field reference {Name:Spec}, up to and including
 * the closing brace. Returns false without writing to Out when the specifier does not parse, which can
 * only occur for templates that were created without validation.
 */
static bool TryFormatFieldWithSpec(
	FUtf8StringBuilderBase& Out,
	FFieldFinder& FieldFinder,
	const FCbFieldView& Field,
	const FUtf8StringView SpecText)
{
	FFormatSpec Spec;
	if (TryParseFormatSpec(SpecText, Spec) == INDEX_NONE)
	{
		return false;
	}
	const int32 DynamicWidth = ResolveDynamicSpecRef(FieldFinder, Spec.WidthRef);
	const int32 DynamicPrecision = ResolveDynamicSpecRef(FieldFinder, Spec.PrecisionRef);
	FormatFieldValueWithSpec(Out, Field, Spec, DynamicWidth, DynamicPrecision);
	return true;
}

/**
 * Adds the value of a field as a text format argument using the format specifier in its field reference.
 *
 * SpecText is the specifier that follows the ':' in a field reference {Name:Spec}, up to and including
 * the closing brace. Returns false without adding an argument when the specifier does not parse or is a
 * no-op, in which case the caller must add the raw field value. Keeping the raw numeric argument for
 * no-op specifiers preserves text modifiers like |plural that match on numeric arguments.
 */
static bool TryAddFieldValueWithSpec(
	FFormatNamedArguments& Out,
	FFieldFinder& FieldFinder,
	const FCbFieldView& Field,
	const FUtf8StringView FieldPath,
	const FUtf8StringView SpecText)
{
	FFormatSpec Spec;
	if (TryParseFormatSpec(SpecText, Spec) == INDEX_NONE)
	{
		return false;
	}
	const int32 DynamicWidth = ResolveDynamicSpecRef(FieldFinder, Spec.WidthRef);
	const int32 DynamicPrecision = ResolveDynamicSpecRef(FieldFinder, Spec.PrecisionRef);

	const FCbValue Accessor = Field.GetValue();
	FNumberFormattingOptions Options;
	bool bIsNoOp = false;
	if (TryMapSpecToNumberFormatting(Spec, Accessor.GetType(), DynamicWidth, DynamicPrecision, Options, bIsNoOp))
	{
		if (bIsNoOp)
		{
			return false;
		}
		switch (Accessor.GetType())
		{
		case ECbFieldType::IntegerPositive:
			Out.Emplace(FString(FieldPath), FText::AsNumber(Accessor.AsIntegerPositive(), &Options));
			return true;
		case ECbFieldType::IntegerNegative:
			Out.Emplace(FString(FieldPath), FText::AsNumber(Accessor.AsIntegerNegative(), &Options));
			return true;
		case ECbFieldType::Float32:
			Out.Emplace(FString(FieldPath), FText::AsNumber(Accessor.AsFloat32(), &Options));
			return true;
		case ECbFieldType::Float64:
			Out.Emplace(FString(FieldPath), FText::AsNumber(Accessor.AsFloat64(), &Options));
			return true;
		default:
			break;
		}
	}

	// Pre-format to an invariant string when the specifier cannot map onto number formatting options.
	TUtf8StringBuilder<128> Text;
	FormatFieldValueWithSpec(Text, Field, Spec, DynamicWidth, DynamicPrecision);
	Out.Emplace(FString(FieldPath), FText::FromString(FString(Text)));
	return true;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A table of localized log formats referenced by log templates.
 */
class FLocalizedLogFormatTable
{
public:
	int32 Add(FTextFormat&& Format)
	{
		TUniqueLock Lock(Mutex);
		return Table.Add({.Format = MoveTemp(Format)});
	}

	int32 Add(const FText& FormatText)
	{
		TUniqueLock Lock(Mutex);
		return Table.Add({.SourceText = FormatText, .bHasFormatSpecs = true});
	}

	void RemoveAt(int32 Index)
	{
		TUniqueLock Lock(Mutex);
		Table.RemoveAt(Index);
	}

	FTextFormat Get(int32 Index)
	{
		TUniqueLock Lock(Mutex);
		FEntry& Entry = Table[Index];
		if (!Entry.bHasFormatSpecs)
		{
			return Entry.Format;
		}
		if (!Entry.CompiledFrom.IdenticalTo(Entry.SourceText))
		{
			// Strip the specifiers from the current display string, which reflects the active
			// translation and culture, because FTextFormat cannot parse them. The source format's
			// specifiers govern value formatting; specifiers in translations are only stripped.
			TStringBuilder<256> Stripped;
			{
				TUtf8StringBuilder<256> Utf8Display(InPlace, Entry.SourceText.ToString());
				TUtf8StringBuilder<256> Utf8Stripped;
				RewriteFormatWithoutSpecs(Utf8Stripped, Utf8Display, ELogFormatDialect::Localized, [](FUtf8StringView, const FFormatSpec*) {});
				Stripped.Append(Utf8Stripped);
			}
			Entry.Format = FTextFormat::FromString(FString(Stripped));
			Entry.CompiledFrom = FTextSnapshot(Entry.SourceText);
		}
		return Entry.Format;
	}

private:
	struct FEntry
	{
		/** The source format string. Only set when bHasFormatSpecs. */
		FText SourceText;
		/** The compiled pattern that formatting uses. Lazily recompiled when bHasFormatSpecs. */
		FTextFormat Format;
		/** Detects display string changes from translation or culture changes. */
		FTextSnapshot CompiledFrom;
		bool bHasFormatSpecs = false;
	};

	TSparseArray<FEntry> Table;
	mutable FTransactionallySafeMutex Mutex;
};

static FLocalizedLogFormatTable& GetLocalizedLogFormatTable()
{
	static FLocalizedLogFormatTable Table;
	return Table;
}

} // UE::Logging::Private

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE
{

class FLogTemplate
{
	using FLogField = Logging::Private::FLogField;

public:
	static FLogTemplate* Create(
		const UTF8CHAR* Format,
		const FLogTemplateOptions& Options,
		const FLogField* Fields,
		int32 FieldCount,
		TFunctionWithContext<void* (int32)> Allocate);

	static FLogTemplate* CreateLocalized(
		const FText& FormatText,
		const UTF8CHAR* Format,
		const FLogTemplateOptions& Options,
		const FLogField* Fields,
		int32 FieldCount,
		TFunctionWithContext<void* (int32)> Allocate);

	static void Destroy(FLogTemplate* Template);

	const UTF8CHAR* GetFormat() const { return StaticFormat; }

	uint8* GetOpData() { return (uint8*)(this + 1); }
	const uint8* GetOpData() const { return (const uint8*)(this + 1); }

	void FormatTo(FUtf8StringBuilderBase& Out, const FCbFieldViewIterator& Fields) const;

	FText FormatToText(const FCbFieldViewIterator& Fields) const;

private:
	void FormatLocalizedTo(FUtf8StringBuilderBase& Out, const FCbFieldViewIterator& Fields) const;

	FText FormatLocalizedToText(const FCbFieldViewIterator& Fields) const;

	inline constexpr explicit FLogTemplate(const UTF8CHAR* Format)
		: StaticFormat(Format)
	{
	}

	FLogTemplate(const FLogTemplate&) = delete;
	FLogTemplate& operator=(const FLogTemplate&) = delete;

	const UTF8CHAR* StaticFormat = nullptr;
};

static_assert(std::is_trivially_destructible_v<FLogTemplate>);

FLogTemplate* FLogTemplate::Create(
	const UTF8CHAR* Format,
	const FLogTemplateOptions& Options,
	const FLogField* Fields,
	const int32 FieldCount,
	TFunctionWithContext<void* (int32)> Allocate)
{
	using namespace Logging::Private;

	const TConstArrayView<FLogField> FieldsView(Fields, FieldCount);
	const bool bFindFields = !!Fields;
	const bool bPositional = !FieldCount || Algo::NoneOf(FieldsView, &FLogField::Name);
	checkf(bPositional || Algo::AllOf(FieldsView, &FLogField::Name),
		TEXT("Log fields must be entirely named or entirely anonymous. [[%hs]]"), Format);
	checkf(bPositional || Algo::AllOf(FieldsView,
		[](const FLogField& Field) { return *Field.Name && *Field.Name != '_' && FAsciiSet::HasOnly(Field.Name, GValidLogFieldName); }),
		TEXT("Log field names must match \"[A-Za-z][A-Za-z0-9_]*\" in [[%hs]]."), Format);

	TArray<FLogTemplateOp, TInlineAllocator<16>> Ops;

	TAnsiStringBuilder<256> FieldPathData;
	TArray<int32, TInlineAllocator<16>> FieldPathSizes;

	int32 FieldSearchIndex = -1;
	int32 FormatFieldCount = 0;
	int32 SymbolSearchOffset = 0;
	for (const UTF8CHAR* TextStart = Format;;)
	{
		constexpr FAsciiSet Brackets("{}");
		const UTF8CHAR* const TextEnd = FAsciiSet::FindFirstOrEnd(TextStart + SymbolSearchOffset, Brackets);
		SymbolSearchOffset = 0;

		// Escaped "{{" or "}}"
		if ((TextEnd[0] == '{' && TextEnd[1] == '{') ||
			(TextEnd[0] == '}' && TextEnd[1] == '}'))
		{
			// Only "{{" or "}}"
			if (TextStart == TextEnd)
			{
				Ops.Add({FLogTemplateOp::OpSkip, 1});
				TextStart = TextEnd + 1;
				SymbolSearchOffset = 1;
			}
			// Text and "{{" or "}}"
			else
			{
				Ops.Add({FLogTemplateOp::OpText, UE_PTRDIFF_TO_INT32(1 + TextEnd - TextStart)});
				Ops.Add({FLogTemplateOp::OpSkip, 1});
				TextStart = TextEnd + 2;
			}
			continue;
		}

		// Text
		if (TextStart != TextEnd)
		{
			Ops.Add({FLogTemplateOp::OpText, UE_PTRDIFF_TO_INT32(TextEnd - TextStart)});
		}

		// End
		if (!*TextEnd)
		{
			Ops.Add({FLogTemplateOp::OpEnd});
			break;
		}

		// Parse and validate the field path.
		const UTF8CHAR* const FieldStart = TextEnd;
		checkf(*FieldStart == '{', TEXT("Log format has an unexpected '%c' character. Use '%c%c' to escape it. [[%hs]]"),
			*FieldStart, *FieldStart, *FieldStart, Format);
		const UTF8CHAR* const FieldPathEnd = FAsciiSet::Skip(FieldStart + 1, GValidLogFieldPath);
		checkf(*FieldPathEnd, TEXT("Log format has an unterminated field reference. Use '{{' to escape '{' if needed. [[%hs]]"), Format);
		checkf(*FieldPathEnd == '}' || *FieldPathEnd == ':', TEXT("Log format has invalid character '%c' in field name. "
			"Use '{{' to escape '{' if needed. Names must match \"[A-Za-z][A-Za-z0-9_]*\". [[%hs]]"), *FieldPathEnd, Format);

		// FieldLen measures {Name} for a plain reference and {Name: for a reference with a format
		// specifier, which keeps the name at (FieldStart + 1, FieldLen - 2) in both cases.
		const int32 FieldLen = UE_PTRDIFF_TO_INT32(FieldPathEnd + 1 - FieldStart);
		checkf(FieldStart[1] != '_', TEXT("Log format uses reserved field name '%s' with leading '_'. "
			"Names must match \"[A-Za-z][A-Za-z0-9_]*\". [[%hs]]"),
			*WriteToString<32>(MakeStringView(FieldStart + 1, FieldLen - 2)), Format);

		// SpecLen measures the specifier text plus the closing brace, so the OpName/OpPath skip
		// followed by the OpSpec skip covers the whole {Name:Spec} reference.
		FFormatSpec Spec;
		int32 SpecLen = 0;
		const UTF8CHAR* FieldEnd = FieldPathEnd + 1;
		if (*FieldPathEnd == ':')
		{
			const int32 SpecCloseOffset = TryParseFormatSpec(FieldPathEnd + 1, Spec);
			checkf(SpecCloseOffset != INDEX_NONE, TEXT("Log format has an invalid format specifier in field '%s'. "
				"Specifiers must match \"[[fill]align][sign][#][0][width][.precision][type]\". [[%hs]]"),
				*WriteToString<32>(MakeStringView(FieldStart + 1, FieldLen - 2)), Format);
			SpecLen = SpecCloseOffset + 1;
			FieldEnd = FieldPathEnd + 1 + SpecLen;
		}

		const int32 FieldPathIndex = FieldPathData.Len();
		FieldPathData.Append(FieldStart + 1, FieldLen - 2);
		const FAnsiStringView FieldPath = FieldPathData.ToView().RightChop(FieldPathIndex);
		FieldPathSizes.Add(FieldPath.Len());

		const bool bHasSubObjectReference = FAsciiSet::HasAny(FieldPath, GFieldPathOperators);
		checkf(!bHasSubObjectReference || Options.bAllowSubObjectReferences,
			TEXT("Log format has a sub-object reference (%c or []) in a context that does not allow them. [[%hs]]"),
			GFieldPathDelimiter, Format);

		if (bFindFields && !bPositional)
		{
			bool bFoundField = false;
			for (int32 SearchCount = FieldCount; SearchCount > 0; --SearchCount)
			{
				FieldSearchIndex = (FieldSearchIndex + 1) % FieldCount;
				if (FieldPath.Equals(Fields[FieldSearchIndex].Name))
				{
					Ops.Add({FLogTemplateOp::OpIndex, FieldSearchIndex});
					bFoundField = true;
					break;
				}
			}
			checkf(bFoundField, TEXT("Log format requires field '%.*hs' which was not provided. [[%hs]]"),
				FieldPath.Len(), FieldPath.GetData(), Format);
		}

		Ops.Add({bHasSubObjectReference ? FLogTemplateOp::OpPath : FLogTemplateOp::OpName, FieldLen});
		++FormatFieldCount;

		if (SpecLen > 0)
		{
			Ops.Add({FLogTemplateOp::OpSpec, SpecLen});
			// Dynamic width/precision references consume positional arguments in textual order after the outer field.
			FormatFieldCount += (Spec.WidthRef.IsEmpty() ? 0 : 1) + (Spec.PrecisionRef.IsEmpty() ? 0 : 1);
			const bool bValidatePresence = bFindFields && !bPositional;
			ValidateSpecFieldRef(Spec.WidthRef, Format, bValidatePresence, Fields, FieldCount, FieldSearchIndex);
			ValidateSpecFieldRef(Spec.PrecisionRef, Format, bValidatePresence, Fields, FieldCount, FieldSearchIndex);
		}

		TextStart = FieldEnd;
	}

	checkf(!bFindFields || !bPositional || FormatFieldCount == FieldCount,
		TEXT("Log format requires %d fields and %d were provided. [[%hs]]"),
		FormatFieldCount, FieldCount, Format);

	const uint32 TotalSize = sizeof(FLogTemplate) + Algo::TransformAccumulate(Ops, FLogTemplateOp::SaveSize, 0);
	FLogTemplate* const Template = new(Allocate(TotalSize)) FLogTemplate(Format);
	uint8* Data = Template->GetOpData();
	for (const FLogTemplateOp& Op : Ops)
	{
		FLogTemplateOp::Save(Op, Data);
	}
	return Template;
}

FLogTemplate* FLogTemplate::CreateLocalized(
	const FText& FormatText,
	const UTF8CHAR* Format,
	const FLogTemplateOptions& Options,
	const FLogField* Fields,
	const int32 FieldCount,
	TFunctionWithContext<void* (int32)> Allocate)
{
	// A localized format string consists of an OpLocalized op followed by a sequence of OpSkip and OpName/OpPath ops
	// that are terminated by an OpEnd op. An OpName/OpPath whose first occurrence has a format specifier is followed
	// by an OpSpec op. Only the first occurrence of each name/path is included and everything else in the format
	// string is skipped. Anything following the last name/path is ignored and not even skipped.

	using namespace Logging::Private;

	const bool bFindFields = !!Fields;
	checkf(!bFindFields || !Options.bAllowSubObjectReferences,
		TEXT("Validation of field names is not compatible with sub-object references. [[%hs]]"), Format);

	TArray<FLogTemplateOp, TInlineAllocator<16>> Ops;
	// The table entry is added after the parse because its contents depend on whether the format has specifiers.
	Ops.Add({FLogTemplateOp::OpLocalized, 0});

	// Track unique field names to avoid adding multiple ops for the same name.
	TAnsiStringBuilder<256> FieldPathData;
	TArray<int32, TInlineAllocator<16>> FieldPathSizes;

	// Parse the format string to find unique field names and optionally validate that required fields are present.
	bool bHasFormatSpecs = false;
	int32 FieldSearchIndex = -1;
	int32 SymbolSearchOffset = 0;
	for (const UTF8CHAR* TextStart = Format;;)
	{
		constexpr FAsciiSet Symbols("`{}");
		const UTF8CHAR* const TextEnd = FAsciiSet::FindFirstOrEnd(TextStart + SymbolSearchOffset, Symbols);
		SymbolSearchOffset = 0;

		// Escaped "``" or "`{" or "`}"
		if (TextEnd[0] == '`' && (TextEnd[1] == '`' || TextEnd[1] == '{' || TextEnd[1] == '}'))
		{
			// Continue the search after the escaped symbol.
			SymbolSearchOffset = UE_PTRDIFF_TO_INT32(2 + TextEnd - TextStart);
			continue;
		}

		// End. Implicitly skips any text after the last field path.
		if (!*TextEnd)
		{
			Ops.Add({FLogTemplateOp::OpEnd});
			break;
		}

		// Parse and validate the field path.
		const UTF8CHAR* const FieldStart = TextEnd;
		checkf(*FieldStart == '{', TEXT("Log format has an unexpected '%c' character. Use '`%c' to escape it. [[%hs]]"),
			*FieldStart, *FieldStart, Format);
		const UTF8CHAR* const FieldPathEnd = FAsciiSet::Skip(FieldStart + 1, GValidLogFieldPath);
		checkf(*FieldPathEnd, TEXT("Log format has an unterminated field reference. Use '`{' to escape '{' if needed. [[%hs]]"), Format);
		checkf(*FieldPathEnd == '}' || *FieldPathEnd == ':', TEXT("Log format has invalid character '%c' in field name. "
			"Use '`{' to escape '{' if needed. Names must match \"[A-Za-z][A-Za-z0-9_]*\". [[%hs]]"),
			*FieldPathEnd, Format);

		// FieldLen measures {Name} for a plain reference and {Name: for a reference with a format
		// specifier, which keeps the name at (FieldStart + 1, FieldLen - 2) in both cases.
		const int32 FieldLen = UE_PTRDIFF_TO_INT32(FieldPathEnd + 1 - FieldStart);
		checkf(FieldStart[1] != '_', TEXT("Log format uses reserved field name '%s' with leading '_'. "
			"Names must match \"[A-Za-z][A-Za-z0-9_]*\". [[%hs]]"),
			*WriteToString<32>(MakeStringView(FieldStart + 1, FieldLen - 2)), Format);

		// SpecLen measures the specifier text plus the closing brace, so the OpName/OpPath skip
		// followed by the OpSpec skip covers the whole {Name:Spec} reference.
		FFormatSpec Spec;
		int32 SpecLen = 0;
		const UTF8CHAR* FieldEnd = FieldPathEnd + 1;
		if (*FieldPathEnd == ':')
		{
			const int32 SpecCloseOffset = TryParseFormatSpec(FieldPathEnd + 1, Spec);
			checkf(SpecCloseOffset != INDEX_NONE, TEXT("Log format has an invalid format specifier in field '%s'. "
				"Specifiers must match \"[[fill]align][sign][#][0][width][.precision][type]\". [[%hs]]"),
				*WriteToString<32>(MakeStringView(FieldStart + 1, FieldLen - 2)), Format);
			SpecLen = SpecCloseOffset + 1;
			FieldEnd = FieldPathEnd + 1 + SpecLen;
		}

		const int32 FieldPathIndex = FieldPathData.Len();
		FieldPathData.Append(FieldStart + 1, FieldLen - 2);
		const FAnsiStringView FieldPath = FieldPathData.ToView().RightChop(FieldPathIndex);

		const bool bHasSubObjectReference = FAsciiSet::HasAny(FieldPath, GFieldPathOperators);
		checkf(!bHasSubObjectReference || Options.bAllowSubObjectReferences,
			TEXT("Log format has a sub-object reference (%c or []) in a context that does not allow them. [[%hs]]"),
			GFieldPathDelimiter, Format);

		// Check if the field path has been seen and skip it if it has.
		const bool bExistingField = !!Algo::FindByPredicate(FieldPathSizes, [FieldPath, Data = FieldPathData.GetData()](int32 Size) mutable
		{
			ON_SCOPE_EXIT { Data += Size; };
			return FieldPath.Equals(MakeStringView(Data, Size));
		});
		if (bExistingField)
		{
			// Continue the search after the repeated field path.
			SymbolSearchOffset = UE_PTRDIFF_TO_INT32(FieldEnd - TextStart);
			FieldPathData.RemoveSuffix(FieldPath.Len());
			continue;
		}
		FieldPathSizes.Add(FieldPath.Len());

		// Skip the text along with any escaped symbols and repeated field paths.
		if (TextStart != TextEnd)
		{
			Ops.Add({FLogTemplateOp::OpSkip, UE_PTRDIFF_TO_INT32(TextEnd - TextStart)});
		}

		if (bFindFields)
		{
			bool bFoundField = false;
			for (int32 SearchCount = FieldCount; SearchCount > 0; --SearchCount)
			{
				FieldSearchIndex = (FieldSearchIndex + 1) % FieldCount;
				if (FieldPath.Equals(Fields[FieldSearchIndex].Name))
				{
					Ops.Add({FLogTemplateOp::OpIndex, FieldSearchIndex});
					bFoundField = true;
					break;
				}
			}
			checkf(bFoundField, TEXT("Log format requires field '%.*hs' which was not provided. [[%hs]]"),
				FieldPath.Len(), FieldPath.GetData(), Format);
		}

		Ops.Add({bHasSubObjectReference ? FLogTemplateOp::OpPath : FLogTemplateOp::OpName, FieldLen});

		if (SpecLen > 0)
		{
			bHasFormatSpecs = true;
			Ops.Add({FLogTemplateOp::OpSpec, SpecLen});
			ValidateSpecFieldRef(Spec.WidthRef, Format, bFindFields, Fields, FieldCount, FieldSearchIndex);
			ValidateSpecFieldRef(Spec.PrecisionRef, Format, bFindFields, Fields, FieldCount, FieldSearchIndex);
		}

		TextStart = FieldEnd;
	}

	// A format with specifiers stores its source text so that Get() can strip the specifiers from
	// the active translation before compiling, because FTextFormat cannot parse them.
	Ops[0].Value = bHasFormatSpecs
		? GetLocalizedLogFormatTable().Add(FormatText)
		: GetLocalizedLogFormatTable().Add(FTextFormat(FormatText));

	const uint32 TotalSize = sizeof(FLogTemplate) + Algo::TransformAccumulate(Ops, FLogTemplateOp::SaveSize, 0);
	FLogTemplate* const Template = new(Allocate(TotalSize)) FLogTemplate(Format);
	uint8* Data = Template->GetOpData();
	for (const FLogTemplateOp& Op : Ops)
	{
		FLogTemplateOp::Save(Op, Data);
	}
	return Template;
}

void FLogTemplate::Destroy(FLogTemplate* Template)
{
	using namespace Logging::Private;

	const uint8* NextOp = Template->GetOpData();
	if (FLogTemplateOp Op = FLogTemplateOp::Load(NextOp); Op.Code == FLogTemplateOp::OpLocalized)
	{
		GetLocalizedLogFormatTable().RemoveAt(Op.Value);
	}
}

void FLogTemplate::FormatTo(FUtf8StringBuilderBase& Out, const FCbFieldViewIterator& Fields) const
{
	using namespace Logging::Private;

	int32 FieldIndexHint = -1;
	const uint8* NextOp = GetOpData();
	const UTF8CHAR* NextFormat = StaticFormat;
	FFieldFinder FieldFinder(NextFormat, Fields);
	for (;;)
	{
		int32 SpecSkipSize = 0;
		const FLogTemplateOp Op = FLogTemplateOp::Load(NextOp);
		switch (Op.Code)
		{
		case FLogTemplateOp::OpLocalized:
			return FormatLocalizedTo(Out, Fields);
		case FLogTemplateOp::OpEnd:
			return;
		case FLogTemplateOp::OpText:
			Out.Append(NextFormat, Op.Value);
			break;
		case FLogTemplateOp::OpIndex:
			FieldIndexHint = Op.Value;
			break;
		case FLogTemplateOp::OpName:
		case FLogTemplateOp::OpPath:
			{
				const FUtf8StringView Path(NextFormat + 1, Op.Value - 2);
				const FCbFieldView Field = Op.Code == FLogTemplateOp::OpName
					? FieldFinder.FindChecked(Path, FieldIndexHint)
					: FieldFinder.FindByPathChecked(Path, FieldIndexHint);
				FieldIndexHint = -1;

				bool bUsedSpec = false;
				if (const uint8* PeekOp = NextOp; FLogTemplateOp::Load(PeekOp).Code == FLogTemplateOp::OpSpec)
				{
					const FLogTemplateOp SpecOp = FLogTemplateOp::Load(NextOp);
					SpecSkipSize = SpecOp.GetSkipSize();
					bUsedSpec = TryFormatFieldWithSpec(Out, FieldFinder, Field, FUtf8StringView(NextFormat + Op.Value, SpecOp.Value));
				}
				if (!bUsedSpec)
				{
					LogFieldValue(Out, Field);
				}
			}
			break;
		}
		NextFormat += Op.GetSkipSize() + SpecSkipSize;
	}
}

FText FLogTemplate::FormatToText(const FCbFieldViewIterator& Fields) const
{
	using namespace Logging::Private;

	const uint8* NextOp = GetOpData();
	if (FLogTemplateOp::Load(NextOp).Code == FLogTemplateOp::OpLocalized)
	{
		return FormatLocalizedToText(Fields);
	}
	else
	{
		TUtf8StringBuilder<512> Builder;
		FormatTo(Builder, Fields);
		return FText::FromStringView(Builder);
	}
}

FORCENOINLINE void FLogTemplate::FormatLocalizedTo(FUtf8StringBuilderBase& Out, const FCbFieldViewIterator& Fields) const
{
	Out.Append(FormatLocalizedToText(Fields).ToString());
}

FText FLogTemplate::FormatLocalizedToText(const FCbFieldViewIterator& Fields) const
{
	using namespace Logging::Private;

	TOptional<FTextFormat> TextFormat;
	FFormatNamedArguments TextFormatArguments;

	int32 FieldIndexHint = -1;
	const uint8* NextOp = GetOpData();
	const UTF8CHAR* NextFormat = StaticFormat;
	FFieldFinder FieldFinder(NextFormat, Fields);
	while (NextOp)
	{
		int32 SpecSkipSize = 0;
		const FLogTemplateOp Op = FLogTemplateOp::Load(NextOp);
		switch (Op.Code)
		{
		case FLogTemplateOp::OpLocalized:
			TextFormat = GetLocalizedLogFormatTable().Get(Op.Value);
			break;
		case FLogTemplateOp::OpEnd:
			NextOp = nullptr;
			break;
		case FLogTemplateOp::OpIndex:
			FieldIndexHint = Op.Value;
			break;
		case FLogTemplateOp::OpName:
		case FLogTemplateOp::OpPath:
			{
				const FUtf8StringView Path(NextFormat + 1, Op.Value - 2);
				const FCbFieldView Field = Op.Code == FLogTemplateOp::OpName
					? FieldFinder.FindChecked(Path, FieldIndexHint)
					: FieldFinder.FindByPathChecked(Path, FieldIndexHint);
				FieldIndexHint = -1;

				bool bUsedSpec = false;
				if (const uint8* PeekOp = NextOp; FLogTemplateOp::Load(PeekOp).Code == FLogTemplateOp::OpSpec)
				{
					const FLogTemplateOp SpecOp = FLogTemplateOp::Load(NextOp);
					SpecSkipSize = SpecOp.GetSkipSize();
					bUsedSpec = TryAddFieldValueWithSpec(TextFormatArguments, FieldFinder, Field,
						Path, FUtf8StringView(NextFormat + Op.Value, SpecOp.Value));
				}
				if (!bUsedSpec)
				{
					AddFieldValue(TextFormatArguments, Path, Field);
				}
			}
			break;
		}
		NextFormat += Op.GetSkipSize() + SpecSkipSize;
	}

	checkf(TextFormat, TEXT("Missing text format when formatting localized template. [[%hs]]"), StaticFormat);
	return FText::Format(*TextFormat, TextFormatArguments);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void Logging::Private::CreateLogTemplate(const UTF8CHAR* Format, const FLogTemplateOptions& Options, const FLogField* Fields, const int32 FieldCount, TFunctionWithContext<void* (int32)> Allocate)
{
	FLogTemplate::Create(Format, Options, Fields, FieldCount, Allocate);
}

void Logging::Private::CreateLocalizedLogTemplate(const FText& FormatText, const UTF8CHAR* Format, const FLogTemplateOptions& Options, const FLogField* Fields, const int32 FieldCount, TFunctionWithContext<void* (int32)> Allocate)
{
	FLogTemplate::CreateLocalized(FormatText, Format, Options, Fields, FieldCount, Allocate);
}

void Logging::Private::CreateLocalizedLogTemplate(const TCHAR* TextNamespace, const TCHAR* TextKey, const UTF8CHAR* Format, const FLogTemplateOptions& Options, const FLogField* Fields, const int32 FieldCount, TFunctionWithContext<void* (int32)> Allocate)
{
	const FText FormatText = FText::AsLocalizable_Advanced(TextNamespace, TextKey, Format);
	FLogTemplate::CreateLocalized(FormatText, Format, Options, Fields, FieldCount, Allocate);
}

void Logging::Private::DestroyLogTemplate(FLogTemplate* Template)
{
	if (Template)
	{
		FLogTemplate::Destroy(Template);
	}
}

void FormatLogTo(FUtf8StringBuilderBase& Out, const FLogTemplate* Template, const FCbFieldViewIterator& Fields)
{
	Template->FormatTo(Out, Fields);
}

void FormatLogTo(FWideStringBuilderBase& Out, const FLogTemplate* Template, const FCbFieldViewIterator& Fields)
{
	TUtf8StringBuilder<256> Utf8;
	Template->FormatTo(Utf8, Fields);
	Out.Append(Utf8);
}

FText FormatLogToText(const FLogTemplate* Template, const FCbFieldViewIterator& Fields)
{
	return Template->FormatToText(Fields);
}

void SerializeLogFormat(FCbWriter& Writer, const FText& Format)
{
	const TOptional<FString> Namespace = FTextInspector::GetNamespace(Format);
	const TOptional<FString> Key = FTextInspector::GetKey(Format);
	const FString& Source = FTextInspector::GetSourceStringRef(Format);
	checkf(Namespace && Key, TEXT("Serializing a localized format string requires a namespace and key. [[%s]]"), *Format.ToString());
	Writer.AddString(ANSITEXTVIEW("$locformat"), Source);
	Writer.AddString(ANSITEXTVIEW("$locns"), *Namespace);
	Writer.AddString(ANSITEXTVIEW("$lockey"), *Key);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FLogTime FLogTime::Now()
{
	FLogTime Time;
	Time.UtcTicks = FDateTime::UtcNow().GetTicks();
	return Time;
}

FLogTime FLogTime::FromUtcTime(const FDateTime& UtcTime)
{
	FLogTime Time;
	Time.UtcTicks = UtcTime.GetTicks();
	return Time;
}

FDateTime FLogTime::GetUtcTime() const
{
	return FDateTime(UtcTicks);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FORCENOINLINE static void FormatDynamicRecordMessageTo(FUtf8StringBuilderBase& Out, const FLogRecord& Record)
{
	const UTF8CHAR* Format = Record.GetFormat();
	if (UNLIKELY(!Format))
	{
		return;
	}

	const TCHAR* TextNamespace = Record.GetTextNamespace();
	const TCHAR* TextKey = Record.GetTextKey();
	checkf(!TextNamespace == !TextKey,
		TEXT("Log record must have both or neither of the text namespace and text key. [[%hs]]"), Format);

	TOptional<FInlineLogTemplate> LocalTemplate;
	TextKey ? LocalTemplate.Emplace(TextNamespace, TextKey, Format) : LocalTemplate.Emplace(Format);
	LocalTemplate->FormatTo(Out, Record.GetFields().CreateViewIterator());
}

void FLogRecord::FormatMessageTo(FUtf8StringBuilderBase& Out) const
{
	using namespace Logging::Private;

	if (GPrependLogContextToLogMessage)
	{
		const FCbObject& LocalFields = Fields;
		for (FCbFieldView NameField : LocalFields[GLogContextsFieldName])
		{
			const FUtf8StringView NameView = NameField.AsString();
			if (FCbFieldView ContextField = LocalFields[NameView])
			{
				Out.Append(NameView);
				if (!ContextField.IsNull())
				{
					Out.AppendChar('(');
					CompactBinaryToCompactJson(ContextField.RemoveName(), Out);
					Out.AppendChar(')');
				}
				Out.AppendChar(':');
				Out.AppendChar(' ');
			}
		}
	}

	if (const FLogTemplate* LocalTemplate = Template)
	{
		return LocalTemplate->FormatTo(Out, Fields.CreateViewIterator());
	}
	FormatDynamicRecordMessageTo(Out, *this);
}

void FLogRecord::FormatMessageTo(FWideStringBuilderBase& Out) const
{
	TUtf8StringBuilder<256> Utf8;
	FormatMessageTo(Utf8);
	Out.Append(Utf8);
}

/** Resolves a dynamic width/precision reference leniently against the top-level fields of a record. */
static int32 ResolveCommonLogSpecRef(const FCbObject& Fields, const FUtf8StringView Ref)
{
	if (Ref.IsEmpty())
	{
		return -1;
	}
	// Only an exact top-level field name resolves. Sub-object paths cannot match a top-level name
	// and resolve as absent, which keeps this conversion free of failure paths.
	FCbFieldView Field = Fields.FindView(Ref);
	const int64 Value = Field.AsInt64();
	if (Field.HasError() || Value < 0)
	{
		return -1;
	}
	return int32(FPlatformMath::Min<int64>(Value, MAX_int32));
}

void FLogRecord::ConvertToCommonLog(FUtf8StringBuilderBase& OutFormat, FCbWriter& OutFields) const
{
	using namespace Logging::Private;
	using FFieldSpecPair = TPair<FUtf8StringView, TOptional<FFormatSpec>>;

	TArray<FFieldSpecPair, TInlineAllocator<16>> FieldSpecs;

	// TODO: Process localized format strings to remove argument modifiers and convert escaped braces.
	if (LIKELY(Format))
	{
		const ELogFormatDialect Dialect = TextKey ? ELogFormatDialect::Localized : ELogFormatDialect::Standard;
		RewriteFormatWithoutSpecs(OutFormat, FUtf8StringView(Format), Dialect,
			[&FieldSpecs](FUtf8StringView FieldPath, const FFormatSpec* Spec)
			{
				// The first occurrence wins, including a spec-less one, to match the approximation
				// used by every other consumer that renders one text per field.
				const bool bSeen = FieldSpecs.ContainsByPredicate(
					[FieldPath](const FFieldSpecPair& Pair) { return Pair.Key.Equals(FieldPath); });
				if (!bSeen)
				{
					FieldSpecs.Emplace(FieldPath, Spec ? TOptional<FFormatSpec>(*Spec) : TOptional<FFormatSpec>());
				}
			});
	}

	for (FCbField& Field : Fields)
	{
		const FUtf8StringView FieldName = Field.GetName();
		// A spec on a sub-object path is stripped from the format but does not pre-format the
		// containing field, because its $text describes the whole field.
		const FFieldSpecPair* SpecPair = FieldSpecs.FindByPredicate(
			[FieldName](const FFieldSpecPair& Pair) { return Pair.Key.Equals(FieldName); });
		const FFormatSpec* Spec = SpecPair && SpecPair->Value.IsSet() ? &SpecPair->Value.GetValue() : nullptr;

		OutFields.SetName(FieldName);
		if (Spec)
		{
			TUtf8StringBuilder<256> Text;
			const int32 DynamicWidth = ResolveCommonLogSpecRef(Fields, Spec->WidthRef);
			const int32 DynamicPrecision = ResolveCommonLogSpecRef(Fields, Spec->PrecisionRef);
			FormatFieldValueWithSpec(Text, Field, *Spec, DynamicWidth, DynamicPrecision);
			OutFields.BeginObject();
			if (FCbArray Array = Field.AsArray(); !Field.HasError())
			{
				OutFields.AddArray(ANSITEXTVIEW("$value"), Array);
			}
			else if (FCbObject Object = Field.AsObject(); !Field.HasError())
			{
				// The spec applies fill/align/width on top of the object's own $text rendering,
				// so any existing $text child is replaced rather than kept.
				for (FCbField& Child : Object)
				{
					if (!Child.GetName().Equals(UTF8TEXTVIEW("$text")))
					{
						OutFields.AddField(Child.GetName(), Child);
					}
				}
			}
			else
			{
				OutFields.AddField(ANSITEXTVIEW("$value"), Field);
			}
			OutFields.AddString(ANSITEXTVIEW("$text"), Text);
			OutFields.EndObject();
		}
		else if (FCbArray Array = Field.AsArray(); !Field.HasError())
		{
			OutFields.BeginObject();
			OutFields.AddArray(ANSITEXTVIEW("$value"), Array);
			TUtf8StringBuilder<256> Text;
			LogFieldValue(Text, Field);
			OutFields.AddString(ANSITEXTVIEW("$text"), Text);
			OutFields.EndObject();
		}
		else if (FCbObject Object = Field.AsObject(); !Field.HasError() && !Object.FindView(ANSITEXTVIEW("$text")))
		{
			OutFields.BeginObject();
			for (FCbField& Child : Object)
			{
				OutFields.AddField(Child.GetName(), Child);
			}
			TUtf8StringBuilder<256> Text;
			LogFieldValue(Text, Field);
			OutFields.AddString(ANSITEXTVIEW("$text"), Text);
			OutFields.EndObject();
		}
		else
		{
			OutFields.AddField(Field);
		}
	}
}

} // UE

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Logging::Private
{

#if NO_LOGGING
FLogCategory<ELogVerbosity::Fatal, ELogVerbosity::Fatal> LogFatal(TEXT("Fatal"));
#endif

thread_local FLogContext* LogContextHead = nullptr;
thread_local FLogContext* LogContextTail = nullptr;

FLogContext::FLogContext(const ANSICHAR* InName)
	: FLogContext(InName, nullptr, nullptr)
{
}

FLogContext::FLogContext(const ANSICHAR* InName, const void* InValue, FLogField::FWriteFn* InWriteValue)
: Name(InName)
, Prev(LogContextTail)
{
	(Prev ? Prev->Next : LogContextHead) = this;
	LogContextTail = this;

	TCbWriter<256> Writer;
	if (InWriteValue)
	{
		InWriteValue(Writer, InValue);
	}
	else
	{
		Writer.AddNull();
	}
	Value.SetNumUninitialized((int32)Writer.GetSaveSize());
	Writer.Save(MakeMemoryView(Value));

	for (FLogContext* Node = Prev; Node; Node = Node->Prev)
	{
		if (FCStringAnsi::Strcmp(Name, Node->Name) == 0)
		{
			Node->bDisabledByNewerContext = true;
			bDisabledOlderContext = true;
		}
	}
}

FLogContext::~FLogContext()
{
	(Prev ? Prev->Next : LogContextHead) = Next;
	(Next ? Next->Prev : LogContextTail) = Prev;

	if (bDisabledOlderContext)
	{
		for (FLogContext* Node = Prev; Node; Node = Node->Prev)
		{
			if (FCStringAnsi::Strcmp(Name, Node->Name) == 0)
			{
				Node->bDisabledByNewerContext = false;
			}
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FLogTemplateFieldIterator
{
public:
	inline explicit FLogTemplateFieldIterator(const FLogTemplate& Template)
		: NextOp(Template.GetOpData())
		, NextFormat(Template.GetFormat())
	{
		++*this;
	}

	FLogTemplateFieldIterator& operator++();
	inline explicit operator bool() const { return !!NextOp; }
	inline const FUtf8StringView& GetName() const { return Name; }

private:
	FUtf8StringView Name;
	FUtf8StringView PendingName;
	const uint8* NextOp = nullptr;
	const UTF8CHAR* NextFormat = nullptr;
};

FLogTemplateFieldIterator& FLogTemplateFieldIterator::operator++()
{
	if (!PendingName.IsEmpty())
	{
		Name = PendingName;
		PendingName.Reset();
		return *this;
	}

	while (NextOp)
	{
		FLogTemplateOp Op = FLogTemplateOp::Load(NextOp);
		ON_SCOPE_EXIT { NextFormat += Op.GetSkipSize(); };
		if (Op.Code == FLogTemplateOp::OpName || Op.Code == FLogTemplateOp::OpPath)
		{
			Name = FUtf8StringView(NextFormat + 1, Op.Value - 2);
			return *this;
		}
		else if (Op.Code == FLogTemplateOp::OpSpec)
		{
			FFormatSpec Spec;
			// NextFormat is one past the ':', so it points at the specifier text covered by Op.Value.
			if (TryParseFormatSpec(FUtf8StringView(NextFormat, Op.Value), Spec) != INDEX_NONE)
			{
				if (!Spec.WidthRef.IsEmpty())
				{
					Name = Spec.WidthRef;
					PendingName = Spec.PrecisionRef;
					return *this;
				}
				if (!Spec.PrecisionRef.IsEmpty())
				{
					Name = Spec.PrecisionRef;
					return *this;
				}
			}
		}
		else if (Op.Code == FLogTemplateOp::OpEnd)
		{
			break;
		}
	}

	NextOp = nullptr;
	Name.Reset();
	return *this;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#if LOGTRACE_ENABLED
// Tracing logs happens in FORCENOINLINE functions because that allows stack space for the message to
// be returned before calling into the output devices.

template <typename StaticLogRecordType>
FORCENOINLINE static void DispatchStaticLogToTrace(const StaticLogRecordType& Log, const FLogCategoryBase& Category, const FLogRecord& Record)
{
	uint64 TraceId = Log.TraceId.load(std::memory_order_relaxed);
	if (TraceId == 0)
	{
		TraceId = FLogTrace::OutputLogMessageSpec(Log.TraceId, &Category, Record.GetVerbosity(), Log.File, Log.Line, TEXT("%s"));
	}

	TStringBuilder<1024> Message;
	Record.FormatMessageTo(Message);
	FLogTrace::OutputLogMessage(TraceId, *Message);
}

struct FDynamicLogTraceEntry
{
	FXxHash128 Key;
	std::atomic<uint64> TraceId = 0;
	bool UEOpEquals(const FXxHash128& Other) const { return Key == Other; }
	bool UEOpEquals(const FDynamicLogTraceEntry& Other) const { return Key == Other.Key; }
	friend uint32 GetTypeHash(const FDynamicLogTraceEntry& Self) { return GetTypeHashHelper(Self.Key); }
};

FORCENOINLINE static void DispatchDynamicLogToTrace(const FLogRecord& Record)
{
	const auto FindOrAddTraceId = [](const FXxHash128& Key) -> std::atomic<uint64>&
	{
		static TCompactSet<TUniqueObj<FDynamicLogTraceEntry>> TraceIds;
		static UE::FSharedMutex Mutex;

		const uint32 KeyHash = GetTypeHash(Key);
		if (UE::TSharedLock Lock(Mutex); TUniqueObj<FDynamicLogTraceEntry>* EntryPtr = TraceIds.FindByHash(KeyHash, Key))
		{
			return (*EntryPtr)->TraceId;
		}
		UE::TUniqueLock Lock(Mutex);
		if (TUniqueObj<FDynamicLogTraceEntry>* EntryPtr = TraceIds.FindByHash(KeyHash, Key))
		{
			return (*EntryPtr)->TraceId;
		}
		return TraceIds[TraceIds.EmplaceByHash(KeyHash, Key)]->TraceId;
	};

	const auto CreateKey = [](const FLogRecord& Record) -> FXxHash128
	{
		struct FKeyState
		{
			uint64 CategoryTraceId = 0;
			uint64 Verbosity = 0;
			int32 FileLen = 0;
			int32 Line = 0;
		};
		static_assert(sizeof(FKeyState) == 24, "Type must contain no padding bytes.");

		const FLogCategoryBase* Category = Record.GetCategory();
		const ANSICHAR* File = Record.GetFile();

		const FKeyState KeyState
		{
			.CategoryTraceId = Category ? Category->GetTraceId() : 0,
			.Verbosity = uint64(Record.GetVerbosity()),
			.FileLen = File ? FCStringAnsi::Strlen(File) : 0,
			.Line = Record.GetLine(),
		};

		FXxHash128Builder Builder;
		Builder.Update(&KeyState, sizeof(KeyState));
		if (File)
		{
			Builder.Update(File, KeyState.FileLen * sizeof(*File));
		}
		return Builder.Finalize();
	};

	const FXxHash128 Key = CreateKey(Record);
	std::atomic<uint64>& TraceId = FindOrAddTraceId(Key);
	uint64 LocalTraceId = TraceId.load(std::memory_order_relaxed);
	if (LocalTraceId == 0)
	{
		LocalTraceId = FLogTrace::OutputLogMessageSpec(TraceId, Record.GetCategory(), Record.GetVerbosity(),
			Record.GetFile(), Record.GetLine(), TEXT("%s"));
	}

	TStringBuilder<1024> Message;
	Record.FormatMessageTo(Message);
	FLogTrace::OutputLogMessage(LocalTraceId, *Message);
}
#endif // LOGTRACE_ENABLED

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#if WITH_EDITORONLY_DATA || WITH_TESTS

/** Active log filters of the scopes declared in Logging/LogFilterScope.h. */
struct FLogFilters
{
	/** Most recent scope of the calling thread. */
	static inline thread_local FLogFilterScope* ThreadHead = nullptr;
	/** Set while the calling thread asks the filters. Avoids filtering what a filter logs. */
	static inline thread_local bool bInFilter = false;

	/** Guards GlobalHead and the links of its scopes. Held shared while the filters for every thread are asked. */
	static inline constinit FSharedMutex GlobalMutex;
	/** Most recent scope for every thread. */
	static inline FLogFilterScope* GlobalHead = nullptr;
	/** Number of scopes for every thread, to avoid the lock when there are none. */
	static inline constinit std::atomic<int32> GlobalCount = 0;

	static void Add(FLogFilterScope& Scope)
	{
		checkf(!bInFilter, TEXT("A log filter must not construct a log filter scope."));
		if (Scope.Threads == ELogFilterThreads::All)
		{
			TUniqueLock Lock(GlobalMutex);
			Link(GlobalHead, Scope);
			GlobalCount.fetch_add(1, std::memory_order_relaxed);
		}
		else
		{
			Link(ThreadHead, Scope);
		}
	}

	static void Remove(FLogFilterScope& Scope)
	{
		checkf(!bInFilter, TEXT("A log filter must not destroy a log filter scope."));
		if (Scope.Threads == ELogFilterThreads::All)
		{
			// Waits for the threads which are asking the filter.
			TUniqueLock Lock(GlobalMutex);
			Unlink(GlobalHead, Scope);
			GlobalCount.fetch_sub(1, std::memory_order_relaxed);
		}
		else
		{
			checkf(Scope.ThreadId == FPlatformTLS::GetCurrentThreadId(),
				TEXT("A log filter scope for the calling thread must be destroyed by the thread which constructed it."));
			Unlink(ThreadHead, Scope);
		}
	}

	/** Whether a filter says to skip the record. Called before the record is written anywhere. */
	inline static bool ShouldSkip(const FLogRecord& Record)
	{
		return UNLIKELY(ThreadHead || GlobalCount.load(std::memory_order_relaxed) != 0) && !bInFilter && AskFilters(Record);
	}

private:
	static void Link(FLogFilterScope*& Head, FLogFilterScope& Scope)
	{
		Scope.Next = Head;
		if (Head)
		{
			Head->Prev = &Scope;
		}
		Head = &Scope;
	}

	static void Unlink(FLogFilterScope*& Head, FLogFilterScope& Scope)
	{
		(Scope.Prev ? Scope.Prev->Next : Head) = Scope.Next;
		if (Scope.Next)
		{
			Scope.Next->Prev = Scope.Prev;
		}
	}

	static bool AnySkips(const FLogFilterScope* Head, const FLogRecord& Record)
	{
		for (const FLogFilterScope* Scope = Head; Scope; Scope = Scope->Next)
		{
			if (Scope->Filter(Record) == ELogFilterResult::Skip)
			{
				return true;
			}
		}
		return false;
	}

	FORCENOINLINE static bool AskFilters(const FLogRecord& Record)
	{
		TGuardValue<bool> InFilter(bInFilter, true);
		if (AnySkips(ThreadHead, Record))
		{
			return true;
		}
		if (GlobalCount.load(std::memory_order_relaxed) != 0)
		{
			TSharedLock Lock(GlobalMutex);
			return AnySkips(GlobalHead, Record);
		}
		return false;
	}
};

#endif // WITH_EDITORONLY_DATA || WITH_TESTS

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// Serializing log fields to compact binary happens in its own function because that allows stack
// space for the writer to be returned before calling into the output devices.
FORCENOINLINE static FCbObject SerializeLogFields(
	const FLogTemplate& Template,
	const FLogField* Fields,
	const int32 FieldCount)
{
	const bool bHasContext = !!LogContextHead;
	if (FieldCount == 0 && !bHasContext)
	{
		return FCbObject();
	}

	TCbWriter<1024> Writer;
	Writer.BeginObject();

	TArray<FUtf8StringView, TInlineAllocator<16>> FieldNames;

	// Anonymous. Extract names from Template.
	if (!Fields->Name)
	{
		FLogTemplateFieldIterator It(Template);
		for (const FLogField* FieldsEnd = Fields + FieldCount; Fields != FieldsEnd; ++Fields, ++It)
		{
			check(It);
			Fields->WriteValue(Writer.SetName(It.GetName()), Fields->Value);
			if (bHasContext)
			{
				FieldNames.Emplace(It.GetName());
			}
		}
		check(!It);
	}
	// Named
	else
	{
		for (const FLogField* FieldsEnd = Fields + FieldCount; Fields != FieldsEnd; ++Fields)
		{
			Fields->WriteValue(Writer.SetName(Fields->Name), Fields->Value);
			if (bHasContext)
			{
				FieldNames.Emplace(Fields->Name);
			}
		}
	}

	if (bHasContext)
	{
		TBitArray<> ActiveContext;
		int32 ContextIndex = 0;

		// Traverse contexts backward and activate any which have a name that has not been seen yet.
		for (FLogContext* Node = LogContextTail; Node; Node = Node->Prev)
		{
			if (!Node->bDisabledByNewerContext)
			{
				const FAnsiStringView NodeName = Node->Name;
				ActiveContext.Add(!FieldNames.FindByPredicate([NodeName](FUtf8StringView Name) { return NodeName.Equals(Name); }));
				++ContextIndex;
			}
		}

		// Traverse contexts forward and copy any which were activated above.
		for (FLogContext* Node = LogContextHead; Node; Node = Node->Next)
		{
			if (!Node->bDisabledByNewerContext && ActiveContext[--ContextIndex])
			{
				Writer.AddField(Node->Name, FCbFieldView(Node->Value.GetData()));
			}
		}

		// Traverse contexts forward and build an array of names in $Contexts.
		Writer.BeginArray(GLogContextsFieldName);
		for (FLogContext* Node = LogContextHead; Node; Node = Node->Next)
		{
			if (!Node->bDisabledByNewerContext)
			{
				Writer.AddString(Node->Name);
			}
		}
		Writer.EndArray();
	}

	Writer.EndObject();
	return Writer.Save().AsObject();
}

inline static FInlineLogTemplate CreateLogTemplate(const FStaticLogRecord& Log, const FLogField* Fields, const int32 FieldCount)
{
	return FInlineLogTemplate(Log.Format, {}, Fields, FieldCount);
}

inline static FInlineLogTemplate CreateLogTemplate(const FStaticLocalizedLogRecord& Log, const FLogField* Fields, const int32 FieldCount)
{
	return FInlineLogTemplate(Log.TextNamespace, Log.TextKey, Log.Format, {}, Fields, FieldCount);
}

template <typename StaticLogRecordType>
inline static FLogRecord CreateLogRecord(const FLogCategoryBase& Category, const StaticLogRecordType& Log, const FLogField* Fields, const int32 FieldCount)
{
	const FInlineLogTemplate Template = CreateLogTemplate(Log, Fields, FieldCount);

	FLogRecord Record;
	Record.SetFormat(Log.Format);
	Record.SetFields(SerializeLogFields(*Template.Get(), Fields, FieldCount));
	Record.SetFile(Log.File);
	Record.SetLine(Log.Line);
	Record.SetCategory(&Category);
	Record.SetCategoryName(Category.GetCategoryName());
	Record.SetVerbosity(Log.Verbosity);
	Record.SetTime(FLogTime::Now());
	return Record;
}

inline static void DispatchLogRecord(const FLogRecord& Record)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_FMsgLogf);

	switch (Record.GetVerbosity())
	{
	case ELogVerbosity::Error:
	case ELogVerbosity::Warning:
	case ELogVerbosity::Display:
	case ELogVerbosity::SetColor:
		GWarn->SerializeRecord(Record);
		break;
	default:
		GLog->SerializeRecord(Record);
		break;
	}

	// Handle `Log <Category> Break`
	if (const FLogCategoryBase* Category = Record.GetCategory(); Category && !(Record.GetVerbosity() & ELogVerbosity::SetColor))
	{
		Category->PostTrigger(Record.GetVerbosity());
	}

#if CSV_PROFILER_STATS
	// Only update the CSV stat if we're not crashing, otherwise things can get messy
	if (LIKELY(!FPlatformMallocCrash::IsActive()))
	{
		CSV_CUSTOM_STAT(FMsgLogf, FMsgLogfCount, 1, ECsvCustomStatOp::Accumulate);
	}
#endif
}

AUTORTFM_DISABLE [[noreturn]] static void DispatchFatalLogRecord(const FLogRecord& Record, void* const ProgramCounter)
{
	TUtf8StringBuilder<512> Message;
	Record.FormatMessageTo(Message);

	StaticFailDebug(TEXT("Fatal error:"), Record.GetFile(), Record.GetLine(), ProgramCounter, *Message);

	UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
	FDebug::ProcessFatalError(ProgramCounter);
}

#if !NO_LOGGING

template <typename StaticLogRecordType>
inline static void DispatchStaticLogRecord(const StaticLogRecordType& Log, const FLogCategoryBase& Category, const FLogRecord& Record)
{
#if WITH_EDITORONLY_DATA || WITH_TESTS
	if (FLogFilters::ShouldSkip(Record))
	{
		return;
	}
#endif

#if LOGTRACE_ENABLED
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(LogChannel))
	{
		DispatchStaticLogToTrace(Log, Category, Record);
	}
#endif

	DispatchLogRecord(Record);
}

void LogWithFieldArray(const FLogCategoryBase& Category, const FStaticLogRecord& Log, const FLogField* Fields, const int32 FieldCount)
{
	DispatchStaticLogRecord(Log, Category, CreateLogRecord(Category, Log, Fields, FieldCount));
}

void LogWithNoFields(const FLogCategoryBase& Category, const FStaticLogRecord& Log)
{
	// A non-null field pointer enables field validation in FLogTemplate::Create.
	static constexpr FLogField EmptyField{};
	LogWithFieldArray(Category, Log, &EmptyField, 0);
}

void LogWithFieldArray(const FLogCategoryBase& Category, const FStaticLocalizedLogRecord& Log, const FLogField* Fields, const int32 FieldCount)
{
	FLogRecord Record = CreateLogRecord(Category, Log, Fields, FieldCount);
	Record.SetTextNamespace(Log.TextNamespace);
	Record.SetTextKey(Log.TextKey);
	DispatchStaticLogRecord(Log, Category, Record);
}

void LogWithNoFields(const FLogCategoryBase& Category, const FStaticLocalizedLogRecord& Log)
{
	// A non-null field pointer enables field validation in FLogTemplate::Create.
	static constexpr FLogField EmptyField{};
	LogWithFieldArray(Category, Log, &EmptyField, 0);
}

#endif // !NO_LOGGING

void FatalLogWithFieldArray(const FLogCategoryBase& Category, const FStaticLogRecord& Log, const FLogField* Fields, const int32 FieldCount, void* const ProgramCounter)
{
	DispatchFatalLogRecord(CreateLogRecord(Category, Log, Fields, FieldCount), ProgramCounter);
}

void FatalLogWithNoFields(const FLogCategoryBase& Category, const FStaticLogRecord& Log, void* const ProgramCounter)
{
	// A non-null field pointer enables field validation in FLogTemplate::Create.
	static constexpr FLogField EmptyField{};
	FatalLogWithFieldArray(Category, Log, &EmptyField, 0, ProgramCounter);
}

void FatalLogWithFieldArray(const FLogCategoryBase& Category, const FStaticLocalizedLogRecord& Log, const FLogField* Fields, const int32 FieldCount, void* const ProgramCounter)
{
	DispatchFatalLogRecord(CreateLogRecord(Category, Log, Fields, FieldCount), ProgramCounter);
}

void FatalLogWithNoFields(const FLogCategoryBase& Category, const FStaticLocalizedLogRecord& Log, void* const ProgramCounter)
{
	// A non-null field pointer enables field validation in FLogTemplate::Create.
	static constexpr FLogField EmptyField{};
	FatalLogWithFieldArray(Category, Log, &EmptyField, 0, ProgramCounter);
}

} // UE::Logging::Private

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Logging::Private
{

static constexpr const UTF8CHAR* const GStaticBasicLogFormat = UTF8TEXT("{Message}");

static FLogTemplate* GetStaticBasicLogTemplate()
{
	static FInlineLogTemplate Template(GStaticBasicLogFormat);
	return Template.Get();
}

// Serializing the log to compact binary happens in its own function because that allows stack
// space for the writer to be returned before calling into the output devices.
FORCENOINLINE static FCbObject SerializeBasicLogMessage(const UTF8CHAR* Format, va_list Args)
{
	TUtf8StringBuilder<512> Message;
	Message.AppendV(Format, Args);

	TCbWriter<512> Writer;
	Writer.BeginObject();

	const FAnsiStringView MessageName = ANSITEXTVIEW("Message");
	Writer.AddString(MessageName, Message);

	if (LogContextHead)
	{
		// Traverse contexts forward and copy any that Message did not override.
		for (FLogContext* Node = LogContextHead; Node; Node = Node->Next)
		{
			const FAnsiStringView Name = Node->Name;
			if (!Node->bDisabledByNewerContext && !Name.Equals(MessageName))
			{
				Writer.AddField(Name, FCbFieldView(Node->Value.GetData()));
			}
		}

		// Traverse contexts forward and build an array of names in $Contexts.
		Writer.BeginArray(GLogContextsFieldName);
		for (FLogContext* Node = LogContextHead; Node; Node = Node->Next)
		{
			if (!Node->bDisabledByNewerContext)
			{
				Writer.AddString(Node->Name);
			}
		}
		Writer.EndArray();
	}

	Writer.EndObject();
	return Writer.Save().AsObject();
}

AUTORTFM_OPEN
static void BasicLogV(FStaticBasicLogRecordParam Log, const FLogCategoryBase& Category, ELogVerbosity::Type Verbosity, va_list Args)
{
#if !NO_LOGGING
	FCbObject Fields = SerializeBasicLogMessage(Log.Format, Args);

	FLogRecord Record;
	Record.SetFormat(GStaticBasicLogFormat);
	Record.SetTemplate(GetStaticBasicLogTemplate());
	Record.SetFields(MoveTemp(Fields));
	Record.SetFile(Log.File);
	Record.SetLine(Log.Line);
	Record.SetCategory(&Category);
	Record.SetCategoryName(Category.GetCategoryName());
	Record.SetVerbosity(Verbosity);
	Record.SetTime(FLogTime::Now());

	DispatchStaticLogRecord(Log, Category, Record);
#endif
}

template <ELogVerbosity::Type Verbosity>
FORCENOINLINE void BasicLog(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...)
{
#if !NO_LOGGING
	va_list Args;
	va_start(Args, Category);
	BasicLogV(Log, *Category, Verbosity, Args);
	va_end(Args);
#endif
}

template CORE_API void BasicLog<ELogVerbosity::Error      >(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
template CORE_API void BasicLog<ELogVerbosity::Warning    >(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
template CORE_API void BasicLog<ELogVerbosity::Display    >(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
template CORE_API void BasicLog<ELogVerbosity::Log        >(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
template CORE_API void BasicLog<ELogVerbosity::Verbose    >(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
template CORE_API void BasicLog<ELogVerbosity::VeryVerbose>(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);
template CORE_API void BasicLog<ELogVerbosity::SetColor   >(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...);

AUTORTFM_OPEN
[[noreturn]] static void BasicFatalLogV(FStaticBasicLogRecordParam Log, void* ProgramCounter, va_list Args)
{
	StaticFailDebugV(TEXT("Fatal error:"), Log.File, Log.Line, ProgramCounter, Log.Format, Args);
	UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
	FDebug::ProcessFatalError(ProgramCounter);
}

FORCENOINLINE void BasicFatalLog(FStaticBasicLogRecordParam Log, const FLogCategoryBase* Category, ...)
{
	va_list Args;
	va_start(Args, Category);
	BasicFatalLogV(Log, PLATFORM_RETURN_ADDRESS(), Args);
}

FORCENOINLINE void DynamicBasicLogV(
	const ANSICHAR* const File,
	const int32 Line,
	const FLogCategoryBase* const Category,
	const FLogCategoryName& CategoryName,
	const ELogVerbosity::Type Verbosity,
	void* ProgramCounter,
	const UTF8CHAR* const Format,
	va_list Args)
{
	if (LIKELY(Verbosity != ELogVerbosity::Fatal))
	{
	#if !NO_LOGGING
		FCbObject Fields = SerializeBasicLogMessage(Format, Args);

		FLogRecord Record;
		Record.SetFormat(GStaticBasicLogFormat);
		Record.SetTemplate(GetStaticBasicLogTemplate());
		Record.SetFields(MoveTemp(Fields));
		Record.SetFile(File);
		Record.SetLine(Line);
		Record.SetCategory(Category);
		Record.SetCategoryName(CategoryName);
		Record.SetVerbosity(Verbosity);
		Record.SetTime(FLogTime::Now());

		DispatchDynamicLogRecord(Record);
	#endif
	}
	else
	{
		ProgramCounter = ProgramCounter ? ProgramCounter : PLATFORM_RETURN_ADDRESS();
		StaticFailDebugV(TEXT("Fatal error:"), File, Line, ProgramCounter, Format, Args);
		UE_DEBUG_BREAK_AND_PROMPT_FOR_REMOTE();
		FDebug::ProcessFatalError(ProgramCounter);
	}
}

FORCENOINLINE void DynamicBasicLog(const ANSICHAR* File, int32 Line, const FLogCategoryBase* Category, const FLogCategoryName& CategoryName, ELogVerbosity::Type Verbosity, void* ProgramCounter, const UTF8CHAR* Format, ...)
{
	va_list Args;
	va_start(Args, Format);
	DynamicBasicLogV(File, Line, Category, CategoryName, Verbosity, ProgramCounter ? ProgramCounter : PLATFORM_RETURN_ADDRESS(), Format, Args);
	va_end(Args);
}

} // UE::Logging::Private

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE
{

FORCENOINLINE void DispatchDynamicLogRecord(const FLogRecord& Record)
{
	// Try to find the category if the pointer on the record is null.
	const FLogCategoryBase* Category = Record.GetCategory();
	if (!Category && !Record.GetCategoryName().IsNone())
	{
		if (FLogSuppressionInterface* Interface = FLogSuppressionInterface::TryGet())
		{
			Category = Interface->FindCategory(Record.GetCategoryName());
		}
	}

	if (const ELogVerbosity::Type Verbosity = ELogVerbosity::Type(Record.GetVerbosity() & ELogVerbosity::VerbosityMask);
		Verbosity != ELogVerbosity::Fatal &&
		(Verbosity > ELogVerbosity::COMPILED_IN_MINIMUM_VERBOSITY || (Category && Category->IsSuppressed(Verbosity))))
	{
		return;
	}

	// When possible and necessary, create a copy of the record with the category and name both populated.
	TOptional<FLogRecord> RecordCopy;
	if (Category && Record.GetCategoryName().IsNone())
	{
		RecordCopy.Emplace(Record);
		RecordCopy->SetCategoryName(Category->GetCategoryName());
	}
	else if (!Record.GetCategory())
	{
		RecordCopy.Emplace(Record);
		RecordCopy->SetCategory(Category);
	}
	const FLogRecord& RecordToDispatch = RecordCopy.Get(Record);

	if ((RecordToDispatch.GetVerbosity() & ELogVerbosity::VerbosityMask) == ELogVerbosity::Fatal)
	{
		Logging::Private::DispatchFatalLogRecord(RecordToDispatch, PLATFORM_RETURN_ADDRESS());
	}

#if WITH_EDITORONLY_DATA || WITH_TESTS
	if (Logging::Private::FLogFilters::ShouldSkip(RecordToDispatch))
	{
		return;
	}
#endif

#if LOGTRACE_ENABLED
	if (Category && UE_TRACE_CHANNELEXPR_IS_ENABLED(LogChannel))
	{
		Logging::Private::DispatchDynamicLogToTrace(RecordToDispatch);
	}
#endif

	Logging::Private::DispatchLogRecord(RecordToDispatch);
}

void VisitLogContext(TFunctionRef<void (const FCbField&)> Visitor)
{
	using namespace UE::Logging::Private;
	for (const FLogContext* Node = LogContextHead; Node; Node = Node->Next)
	{
		if (!Node->bDisabledByNewerContext)
		{
			TCbWriter<256> Writer;
			Writer.AddField(Node->Name, FCbFieldView(Node->Value.GetData()));
			Visitor(Writer.Save());
		}
	}
}

} // UE

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#if WITH_EDITORONLY_DATA || WITH_TESTS

namespace UE
{

FLogFilterScope::FLogFilterScope(ELogFilterThreads InThreads, TNotNull<TUniqueFunction<ELogFilterResult (const FLogRecord& Record)>> InFilter)
	: Filter(MoveTemp(InFilter))
	, Threads(InThreads)
	, ThreadId(FPlatformTLS::GetCurrentThreadId())
{
	Logging::Private::FLogFilters::Add(*this);
}

FLogFilterScope::~FLogFilterScope()
{
	Logging::Private::FLogFilters::Remove(*this);
}

} // UE

#endif // WITH_EDITORONLY_DATA || WITH_TESTS
