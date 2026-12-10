// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/TextPersistence.h"

#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/ITextData.h"
#include "Internationalization/TextHistory.h"

namespace TextPersistence
{

FCulturePtr CultureFromName(const FString& CultureName)
{
	return CultureName.IsEmpty() ? FCulturePtr() : FInternationalization::Get().GetCulture(CultureName);
}

} // namespace

FString FTextPersistence::EmptyString;

const FTextHistory& FTextPersistence::GetHistory(const FText& Text)
{
	// FText befriends FTextPersistence, so the private text data is reachable here.
	return Text.GetTextData().GetTextHistory();
}

ETextPersistenceKind FTextPersistence::GetKind(const FText& Text)
{
	// Empty and culture-invariant texts carry no persistable history; the raw string is the identity.
	if (Text.IsEmpty() || Text.IsCultureInvariant())
	{
		return ETextPersistenceKind::CultureInvariant;
	}

	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::Base:				return ETextPersistenceKind::Localized;
	case ETextHistoryType::StringTableEntry:	return ETextPersistenceKind::StringTableEntry;
	case ETextHistoryType::NamedFormat:			return ETextPersistenceKind::NamedFormat;
	case ETextHistoryType::OrderedFormat:		return ETextPersistenceKind::OrderedFormat;
	case ETextHistoryType::ArgumentFormat:		return ETextPersistenceKind::ArgumentFormat;
	case ETextHistoryType::AsNumber:			return ETextPersistenceKind::AsNumber;
	case ETextHistoryType::AsPercent:			return ETextPersistenceKind::AsPercent;
	case ETextHistoryType::AsCurrency:			return ETextPersistenceKind::AsCurrency;
	case ETextHistoryType::AsDate:				return ETextPersistenceKind::AsDate;
	case ETextHistoryType::AsTime:				return ETextPersistenceKind::AsTime;
	case ETextHistoryType::AsDateTime:			return ETextPersistenceKind::AsDateTime;
	case ETextHistoryType::Transform:			return ETextPersistenceKind::Transform;
	default:
		// todo: TextGenerator is currently unsupported.
		checkf(false, TEXT("FTextPersistence::GetKind: history type %d is not supported for persistence"), (int32)History.GetType());
		return ETextPersistenceKind::CultureInvariant;
	}
}

//////////////////////////////////////////////////////////////////////////
// Save-side accessors

const FString& FTextPersistence::GetSourceString(const FText& Text)
{
	return Text.GetTextData().GetSourceString();
}

FTextId FTextPersistence::GetTextId(const FText& Text)
{
	return GetHistory(Text).GetTextId();
}

uint32 FTextPersistence::GetLocalizedFlags(const FText& Text)
{
	// Match how FText::SerializeText normalizes flags for persistent saves: the conversion flags
	// describe how the in-memory text was produced, not its persisted identity.
	return Text.Flags & ~(ETextFlag::ConvertedProperty | ETextFlag::InitializedFromString);
}

void FTextPersistence::GetStringTableIdAndKey(const FText& Text, FName& OutTableId, FTextKey& OutKey)
{
	static_cast<const FTextHistory_StringTableEntry&>(GetHistory(Text)).GetTableIdAndKey(OutTableId, OutKey);
}

const FTextFormat& FTextPersistence::GetFormatPattern(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::NamedFormat:			return static_cast<const FTextHistory_NamedFormat&>(History).SourceFmt;
	case ETextHistoryType::OrderedFormat:		return static_cast<const FTextHistory_OrderedFormat&>(History).SourceFmt;
	case ETextHistoryType::ArgumentFormat:		return static_cast<const FTextHistory_ArgumentDataFormat&>(History).SourceFmt;
	default:
		{
			check(false);
			static FTextFormat GEmptyFormat;
			return GEmptyFormat;
		}
	}
}

FFormatNamedArguments FTextPersistence::GetFormatArguments(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::NamedFormat:
		return static_cast<const FTextHistory_NamedFormat&>(History).Arguments;
	case ETextHistoryType::ArgumentFormat:
	{
		// ArgumentData histories round-trip through the named-argument form (as GetHistoricFormatData exposes them).
		const TArray<FFormatArgumentData>& ArgumentData = static_cast<const FTextHistory_ArgumentDataFormat&>(History).Arguments;
		FFormatNamedArguments NamedArguments;
		NamedArguments.Reserve(ArgumentData.Num());
		for (const FFormatArgumentData& Argument : ArgumentData)
		{
			NamedArguments.Add(Argument.ArgumentName, Argument.ToArgumentValue());
		}
		return NamedArguments;
	}
	default:
		check(false);
		return {};
	}
}

const FFormatOrderedArguments& FTextPersistence::GetOrderedArguments(const FText& Text)
{
	return static_cast<const FTextHistory_OrderedFormat&>(GetHistory(Text)).Arguments;
}

const FFormatArgumentValue& FTextPersistence::GetNumericSourceValue(const FText& Text)
{
	return static_cast<const FTextHistory_FormatNumber&>(GetHistory(Text)).SourceValue;
}

const FNumberFormattingOptions* FTextPersistence::GetNumericOptions(const FText& Text)
{
	const TOptional<FNumberFormattingOptions>& Options = static_cast<const FTextHistory_FormatNumber&>(GetHistory(Text)).FormatOptions;
	return Options.IsSet() ? &Options.GetValue() : nullptr;
}

const FString& FTextPersistence::GetNumericCultureName(const FText& Text)
{
	const FCulturePtr& Culture = static_cast<const FTextHistory_FormatNumber&>(GetHistory(Text)).TargetCulture;
	return Culture.IsValid() ? Culture->GetName() : EmptyString;
}

const FString& FTextPersistence::GetCurrencyCode(const FText& Text)
{
	return static_cast<const FTextHistory_AsCurrency&>(GetHistory(Text)).CurrencyCode;
}

FDateTime FTextPersistence::GetSourceDateTime(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::AsDate:		return static_cast<const FTextHistory_AsDate&>(History).SourceDateTime;
	case ETextHistoryType::AsTime:		return static_cast<const FTextHistory_AsTime&>(History).SourceDateTime;
	case ETextHistoryType::AsDateTime:	return static_cast<const FTextHistory_AsDateTime&>(History).SourceDateTime;
	default:
		check(false);
		return FDateTime();
	}
}

int8 FTextPersistence::GetDateStyle(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::AsDate:		return (int8)static_cast<const FTextHistory_AsDate&>(History).DateStyle;
	case ETextHistoryType::AsDateTime:	return (int8)static_cast<const FTextHistory_AsDateTime&>(History).DateStyle;
	default:
		check(false);
		return 0;
	}
}

int8 FTextPersistence::GetTimeStyle(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::AsTime:		return (int8)static_cast<const FTextHistory_AsTime&>(History).TimeStyle;
	case ETextHistoryType::AsDateTime:	return (int8)static_cast<const FTextHistory_AsDateTime&>(History).TimeStyle;
	default:
		check(false);
		return 0;
	}
}

const FString& FTextPersistence::GetCustomPattern(const FText& Text)
{
	return static_cast<const FTextHistory_AsDateTime&>(GetHistory(Text)).CustomPattern;
}

const FString& FTextPersistence::GetTimeZone(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	switch (History.GetType())
	{
	case ETextHistoryType::AsDate:		return static_cast<const FTextHistory_AsDate&>(History).TimeZone;
	case ETextHistoryType::AsTime:		return static_cast<const FTextHistory_AsTime&>(History).TimeZone;
	case ETextHistoryType::AsDateTime:	return static_cast<const FTextHistory_AsDateTime&>(History).TimeZone;
	default:
		check(false);
		return EmptyString;
	}
}

const FString& FTextPersistence::GetDateTimeCultureName(const FText& Text)
{
	const FTextHistory& History = GetHistory(Text);
	const FCulturePtr* Culture = nullptr;
	switch (History.GetType())
	{
	case ETextHistoryType::AsDate:		Culture = &static_cast<const FTextHistory_AsDate&>(History).TargetCulture; break;
	case ETextHistoryType::AsTime:		Culture = &static_cast<const FTextHistory_AsTime&>(History).TargetCulture; break;
	case ETextHistoryType::AsDateTime:	Culture = &static_cast<const FTextHistory_AsDateTime&>(History).TargetCulture; break;
	default:
		check(false);
		return EmptyString;
	}
	return Culture->IsValid() ? (*Culture)->GetName() : EmptyString;
}

const FText& FTextPersistence::GetTransformSourceText(const FText& Text)
{
	return static_cast<const FTextHistory_Transform&>(GetHistory(Text)).SourceText;
}

uint8 FTextPersistence::GetTransformType(const FText& Text)
{
	return (uint8)static_cast<const FTextHistory_Transform&>(GetHistory(Text)).TransformType;
}

//////////////////////////////////////////////////////////////////////////
// Load-side factories

FText FTextPersistence::ConstructCultureInvariant(FString&& String)
{
	return String.IsEmpty() ? FText::GetEmpty() : FText::AsCultureInvariant(MoveTemp(String));
}

FText FTextPersistence::ConstructLocalized(FString&& Source, const FTextKey& Namespace, const FTextKey& Key, uint32 Flags)
{
	// FText's private localizable constructor preserves the persisted namespace/key/flags exactly,
	// unlike AsLocalizable_Advanced which mints a fresh key. Reachable here via friendship.
	return FText(MoveTemp(Source), Namespace, Key, Flags);
}

#if WITH_EDITORONLY_DATA
FText FTextPersistence::ConstructLocalizedWithNotes(FString&& Source, const FTextKey& Namespace, const FTextKey& Key, FString&& DevNotes, uint32 Flags)
{
	return FText(MoveTemp(Source), Namespace, Key, MoveTemp(DevNotes), Flags);
}
#endif

FText FTextPersistence::ConstructStringTable(FName TableId, const FTextKey& Key)
{
	return FText::FromStringTable(TableId, Key, EStringTableLoadingPolicy::FindOrLoad);
}

FText FTextPersistence::ConstructNamedFormat(FTextFormat&& Pattern, FFormatNamedArguments&& Arguments)
{
	return FText::Format(MoveTemp(Pattern), MoveTemp(Arguments));
}

FText FTextPersistence::ConstructOrderedFormat(FTextFormat&& Pattern, FFormatOrderedArguments&& Arguments)
{
	return FText::Format(MoveTemp(Pattern), MoveTemp(Arguments));
}

template <typename FactoryType>
FText FTextPersistence::ConstructNumeric(const FFormatArgumentValue& Value, FactoryType&& Factory)
{
	switch (Value.GetType())
	{
	case EFormatArgumentType::Int:		return Factory(Value.GetIntValue());
	case EFormatArgumentType::UInt:		return Factory(Value.GetUIntValue());
	case EFormatArgumentType::Float:	return Factory(Value.GetFloatValue());
	case EFormatArgumentType::Double:	return Factory(Value.GetDoubleValue());
	default:							check(false); return FText::GetEmpty();
	}
}

FText FTextPersistence::ConstructAsNumber(const FFormatArgumentValue& Value, const FNumberFormattingOptions* Options, const FString& CultureName)
{
	const FCulturePtr Culture = TextPersistence::CultureFromName(CultureName);
	return ConstructNumeric(Value, [Options, &Culture](auto TypedValue)
	{
		return FText::AsNumber(TypedValue, Options, Culture);
	});
}

FText FTextPersistence::ConstructAsPercent(const FFormatArgumentValue& Value, const FNumberFormattingOptions* Options, const FString& CultureName)
{
	// AsPercent only formats floating-point values; integral source values widen to double.
	const FCulturePtr Culture = TextPersistence::CultureFromName(CultureName);
	return ConstructNumeric(Value, [Options, &Culture](auto TypedValue)
	{
		return FText::AsPercent((double)TypedValue, Options, Culture);
	});
}

FText FTextPersistence::ConstructAsCurrency(const FFormatArgumentValue& Value, const FString& CurrencyCode, const FNumberFormattingOptions* Options, const FString& CultureName)
{
	// FText::AsCurrency stores its argument verbatim as the history's source value, so passing the
	// stored value back through AsCurrency reproduces the same history (AsCurrencyBase would not).
	const FCulturePtr Culture = TextPersistence::CultureFromName(CultureName);
	return ConstructNumeric(Value, [&CurrencyCode, Options, &Culture](auto TypedValue)
	{
		return FText::AsCurrency(TypedValue, CurrencyCode, Options, Culture);
	});
}

FText FTextPersistence::ConstructAsDate(FDateTime DateTime, int8 DateStyle, const FString& TimeZone, const FString& CultureName)
{
	return FText::AsDate(DateTime, (EDateTimeStyle::Type)DateStyle, TimeZone, TextPersistence::CultureFromName(CultureName));
}

FText FTextPersistence::ConstructAsTime(FDateTime DateTime, int8 TimeStyle, const FString& TimeZone, const FString& CultureName)
{
	return FText::AsTime(DateTime, (EDateTimeStyle::Type)TimeStyle, TimeZone, TextPersistence::CultureFromName(CultureName));
}

FText FTextPersistence::ConstructAsDateTime(FDateTime DateTime, int8 DateStyle, int8 TimeStyle, const FString& CustomPattern, const FString& TimeZone, const FString& CultureName)
{
	const FCulturePtr Culture = TextPersistence::CultureFromName(CultureName);
	if ((EDateTimeStyle::Type)DateStyle == EDateTimeStyle::Custom)
	{
		return FText::AsDateTime(DateTime, CustomPattern, TimeZone, Culture);
	}
	return FText::AsDateTime(DateTime, (EDateTimeStyle::Type)DateStyle, (EDateTimeStyle::Type)TimeStyle, TimeZone, Culture);
}

FText FTextPersistence::ConstructTransform(FText&& SourceText, uint8 TransformType)
{
	switch ((FTextHistory_Transform::ETransformType)TransformType)
	{
	case FTextHistory_Transform::ETransformType::ToLower:	return SourceText.ToLower();
	case FTextHistory_Transform::ETransformType::ToUpper:	return SourceText.ToUpper();
	default:												check(false); return MoveTemp(SourceText);
	}
}
