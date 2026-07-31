// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Algo/Find.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextKey.h"
#include "Internationalization/TextPersistence.h"
#include "Misc/DateTime.h"
#include "NessBind.h"
#include "NessBuild.h"
#include "NessCtti.h"
#include "NessLoad.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "NessUeCoreBindings.h"
#include "NessUObjectRuntime.h"
#include "NessUObjectMetaBindingsInternal.h"

NESS_REFLECT_ENUM(, ERoundingMode, HalfToEven, HalfFromZero, HalfToZero, FromZero, ToZero, ToNegativeInfinity, ToPositiveInfinity);
NESS_REFLECT_STRUCT(, FNumberFormattingOptions, void, AlwaysSign, UseGrouping, IndicateNearlyInteger, RoundingMode, MinimumIntegralDigits, MaximumIntegralDigits, MinimumFractionalDigits, MaximumFractionalDigits);

namespace UE::Ness
{

struct FTextKeyBinding;
struct FTextIdBinding;
struct FTextFormatBinding;
struct FFormatArgumentValueBinding;
struct FTextBinding;

template<> struct TCustomBind<FText> { using Type = FTextBinding; };

template<> struct TTypename<FTextKey> { inline static constexpr std::string_view RangeBindName = "TextKey"; };
template<> struct TRangeBind<FTextKey> { using Type = FTextKeyBinding; };

template<> struct TTypename<FTextId> { inline static constexpr std::string_view DeclName = "TextId"; };
template<> struct TCustomBind<FTextId> { using Type = FTextIdBinding; };
template<> struct TTypename<FTextFormat> { inline static constexpr std::string_view DeclName = "TextFormat"; };
template<> struct TCustomBind<FTextFormat> { using Type = FTextFormatBinding; };
template<> struct TTypename<FFormatArgumentValue> { inline static constexpr std::string_view DeclName = "FormatArgumentValue"; };
template<> struct TCustomBind<FFormatArgumentValue> { using Type = FFormatArgumentValueBinding; };

template<> struct TOccupancyOf<FText> : FRequireAll {};
template<> struct TOccupancyOf<FTextId> : FRequireAll {};
template<> struct TOccupancyOf<FTextFormat> : FRequireAll {};

////////////////////////////////////////////////////////////////////////////////////////////////
// FTextKeyBinding, FTextIdBinding, FTextFormatBinding, FFormatArgumentValueBinding member bindings used across different FText payloads

// Member serializer for FTextKey; used by the Localized (via FTextId) and StringTable payloads.
struct FTextKeyBinding : TStringBinding<FString>
{
	using TStringBinding<FString>::TStringBinding;
	inline static constexpr std::string_view BindName = "TextKey";

	virtual void SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const override;
	virtual void LoadLeaves(void* Range, FLeafRangeLoadView Items) const override;
	virtual bool DiffLeaves(const void* RangeA, const void* RangeB) const override;
};

// Member serializer for FTextId (namespace + key); used by the Localized payload.
struct FTextIdBinding : ICustomBinding
{
	UE_CUSTOM_BIND_MEMBERS(FTextId, Namespace, Key);
	const TMemberSerializer<FTextKey> TextKeySerializer;

	template<class Ids>
	FTextIdBinding(TCustomSpecifier<Ids, NumMembers>& Spec)
	: TextKeySerializer(Spec, MemberIds)
	{
		Spec.Members[M::Namespace]	= TextKeySerializer.SpecMember();
		Spec.Members[M::Key]		= TextKeySerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FTextId& Src, const FTextId* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::Namespace], TextKeySerializer.SaveMember(Src.GetNamespace(), Ctx));
		Dst.Add(MemberIds[M::Key], TextKeySerializer.SaveMember(Src.GetKey(), Ctx));
	}

	void Load(FTextId& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FTextKey LoadedNamespace;
		FTextKey LoadedKey;
		TextKeySerializer.LoadMember(LoadedNamespace, Members);
		TextKeySerializer.LoadMember(LoadedKey, Members);
		Dst = FTextId(LoadedNamespace, LoadedKey);
	}

	static bool Diff(const FTextId& A, const FTextId& B, const FBindContext&)
	{
		return A != B;
	}
};

// Member serializer for FTextFormat (the pattern); used by the NamedFormat and OrderedFormat payloads.
struct FTextFormatBinding : ICustomBinding
{
	UE_CUSTOM_BIND_MEMBERS(FTextFormat, SourceText);
	const TMemberSerializer<FText> SourceText;

	template<class Ids>
	FTextFormatBinding(TCustomSpecifier<Ids, NumMembers>& Spec)
	: SourceText(Spec, MakeArrayView(&MemberIds[M::SourceText], 1))
	{
		Spec.Members[M::SourceText] = SourceText.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FTextFormat& Src, const FTextFormat* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::SourceText], SourceText.SaveMember(Src.GetSourceText(), Ctx));
	}

	void Load(FTextFormat& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FText LoadedSourceText;
		SourceText.LoadMember(LoadedSourceText, Members);
		Dst = FTextFormat(LoadedSourceText);
	}

	static bool Diff(const FTextFormat& A, const FTextFormat& B, const FBindContext&)
	{
		return !A.IdenticalTo(B, ETextIdenticalModeFlags::DeepCompare);
	}
};

// Member serializer for FFormatArgumentValue; used by the format-argument and numeric-source payloads.
struct FFormatArgumentValueBinding : ICustomBinding
{
	UE_CUSTOM_BIND_MEMBERS(FFormatArgumentValue, Int, UInt, Float, Double, Gender, Text);
	const FDualStructId TextBindId;

	template<class Ids>
	FFormatArgumentValueBinding(TCustomSpecifier<Ids, NumMembers>& Spec)
	: TextBindId(GetStructDualId<Ids, FText>())
	{
		Spec.Members[M::Int]	= Specify<int64>();
		Spec.Members[M::UInt]	= Specify<uint64>();
		Spec.Members[M::Float]	= Specify<float>();
		Spec.Members[M::Double]	= Specify<double>();
		Spec.Members[M::Gender]	= Specify<uint8>();
		Spec.Members[M::Text]	= FMemberSpec(TextBindId);
	}

	void Save(FMemberBuilder& Dst, const FFormatArgumentValue& Src, const FFormatArgumentValue* Default, const FSaveContext& Ctx) const
	{
		switch (Src.GetType())
		{
		case EFormatArgumentType::Int:		Dst.Add(MemberIds[M::Int], Src.GetIntValue()); break;
		case EFormatArgumentType::UInt:		Dst.Add(MemberIds[M::UInt], Src.GetUIntValue()); break;
		case EFormatArgumentType::Float:	Dst.Add(MemberIds[M::Float], Src.GetFloatValue()); break;
		case EFormatArgumentType::Double:	Dst.Add(MemberIds[M::Double], Src.GetDoubleValue()); break;
		case EFormatArgumentType::Gender:	Dst.Add(MemberIds[M::Gender], (uint8)Src.GetGenderValue()); break;
		case EFormatArgumentType::Text:		Dst.AddStruct(MemberIds[M::Text], TextBindId, SaveStruct(&Src.GetTextValue(), TextBindId, Ctx)); break;
		default:							check(false); break;
		}
	}

	void Load(FFormatArgumentValue& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		const FMemberId* DeclaredName = Algo::Find(MemberIds, Members.PeekName());
		check(DeclaredName);
		switch (DeclaredName - &MemberIds[0])
		{
		case M::Int:	Dst = FFormatArgumentValue(Members.GrabLeaf().As<int64>()); break;
		case M::UInt:	Dst = FFormatArgumentValue(Members.GrabLeaf().As<uint64>()); break;
		case M::Float:	Dst = FFormatArgumentValue(Members.GrabLeaf().As<float>()); break;
		case M::Double:	Dst = FFormatArgumentValue(Members.GrabLeaf().As<double>()); break;
		case M::Gender:	Dst = FFormatArgumentValue((ETextGender)Members.GrabLeaf().As<uint8>()); break;
		case M::Text:
		{
			FText Value;
			LoadStruct(&Value, Members.GrabStruct());
			Dst = FFormatArgumentValue(MoveTemp(Value));
			break;
		}
		default: check(false); break;
		}
	}

	static bool Diff(const FFormatArgumentValue& A, const FFormatArgumentValue& B, const FBindContext&)
	{
		return !A.IdenticalTo(B, ETextIdenticalModeFlags::DeepCompare);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////
// Per-kind bindings. Each binds over the live FText, reads its history through FTextPersistence on
// save, and reconstructs through FTextPersistence factories on load. Each declares its own name so it
// registers under a distinct id; the top-level FTextBinding dispatches to it by kind.

// Shared base for every per-kind FText payload binding below (all ETextPersistenceKind values).
struct FTextBindingBase : ICustomBinding
{
	static bool Diff(const FText& A, const FText& B, const FBindContext&);
};

// FText payload for ETextPersistenceKind::CultureInvariant (empty and culture-invariant text).
struct FTextInvariantBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextInvariant"; };

	UE_CUSTOM_BIND_MEMBERS(FText, String);
	const TMemberSerializer<FString> StringSerializer;

	FTextInvariantBinding(TPropertySpecifier<NumMembers>& Spec)
	 : StringSerializer(Spec, MakeArrayView(&MemberIds[M::String], 1))
	{
		Spec.Members[M::String] = StringSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		const FString& SourceString = FTextPersistence::GetSourceString(Src);
		Dst.Add(MemberIds[M::String], StringSerializer.SaveMember(SourceString, Ctx));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FString LoadedString;
		StringSerializer.LoadMember(LoadedString, Members);
		Dst = FTextPersistence::ConstructCultureInvariant(MoveTemp(LoadedString));
	}
};

// FText payload for ETextPersistenceKind::Localized.
struct FTextLocalizedBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextLocalized"; };

#if WITH_EDITORONLY_DATA
	UE_CUSTOM_BIND_MEMBERS(FText, TextId, Source, Flags, DevNotes);
#else
	UE_CUSTOM_BIND_MEMBERS(FText, TextId, Source, Flags);
#endif
	const TMemberSerializer<FTextId> TextIdSerializer;
	const TMemberSerializer<FString> SourceSerializer;
#if WITH_EDITORONLY_DATA
	const TMemberSerializer<FString> DevNotes;
#endif

	FTextLocalizedBinding(TPropertySpecifier<NumMembers>& Spec)
	: TextIdSerializer(Spec, MakeArrayView(&MemberIds[M::TextId], 1))
	, SourceSerializer(Spec, MakeArrayView(&MemberIds[M::Source], 1))
#if WITH_EDITORONLY_DATA
	, DevNotes(Spec, MakeArrayView(&MemberIds[M::DevNotes], 1))
#endif
	{
		Spec.Members[M::TextId]		= TextIdSerializer.SpecMember();
		Spec.Members[M::Source]		= SourceSerializer.SpecMember();
		Spec.Members[M::Flags]		= Specify<uint32>();
#if WITH_EDITORONLY_DATA
		Spec.Members[M::DevNotes]	= DevNotes.SpecMember();
#endif
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		const FString& SourceString = FTextPersistence::GetSourceString(Src);

		Dst.Add(MemberIds[M::TextId], TextIdSerializer.SaveMember(FTextPersistence::GetTextId(Src), Ctx));
		Dst.Add(MemberIds[M::Source], SourceSerializer.SaveMember(SourceString, Ctx));
		Dst.Add(MemberIds[M::Flags], FTextPersistence::GetLocalizedFlags(Src));
#if WITH_EDITORONLY_DATA
		Dst.Add(MemberIds[M::DevNotes], DevNotes.SaveMember(Src.GetDevNotes(), Ctx));
#endif
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FTextId LoadedTextId;
		FString LoadedSource;
		TextIdSerializer.LoadMember(LoadedTextId, Members);
		SourceSerializer.LoadMember(LoadedSource, Members);
		const uint32 LoadedFlags = Members.GrabLeaf().As<uint32>();
#if WITH_EDITORONLY_DATA
		FString LoadedDevNotes;
		DevNotes.LoadMember(LoadedDevNotes, Members);
		Dst = FTextPersistence::ConstructLocalizedWithNotes(MoveTemp(LoadedSource), LoadedTextId.GetNamespace(), LoadedTextId.GetKey(), MoveTemp(LoadedDevNotes), LoadedFlags);
#else
		Dst = FTextPersistence::ConstructLocalized(MoveTemp(LoadedSource), LoadedTextId.GetNamespace(), LoadedTextId.GetKey(), LoadedFlags);
#endif
	}
};

// FText payload for ETextPersistenceKind::StringTableEntry.
struct FTextStringTableBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextStringTable"; };
	UE_CUSTOM_BIND_MEMBERS(FText, TableId, Key);

	const TMemberSerializer<FName> TableIdSerializer;
	const TMemberSerializer<FTextKey> KeySerializer;

	FTextStringTableBinding(TPropertySpecifier<NumMembers>& Spec)
	: TableIdSerializer(Spec, MakeArrayView(&MemberIds[M::TableId], 1))
	, KeySerializer(Spec, MakeArrayView(&MemberIds[M::Key], 1))
	{
		Spec.Members[M::TableId]	= TableIdSerializer.SpecMember();
		Spec.Members[M::Key]		= KeySerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		FName LoadedTableId;
		FTextKey LoadedKey;
		FTextPersistence::GetStringTableIdAndKey(Src, LoadedTableId, LoadedKey);
		Dst.Add(MemberIds[M::TableId], TableIdSerializer.SaveMember(LoadedTableId, Ctx));
		Dst.Add(MemberIds[M::Key], KeySerializer.SaveMember(LoadedKey, Ctx));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FName LoadedTableId;
		FTextKey LoadedKey;
		TableIdSerializer.LoadMember(LoadedTableId, Members);
		KeySerializer.LoadMember(LoadedKey, Members);
		Dst = FTextPersistence::ConstructStringTable(LoadedTableId, LoadedKey);
	}
};

// FText payload for ETextPersistenceKind::NamedFormat and ArgumentFormat (both persist as named pairs).
struct FTextNamedFormatBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextNamedFormat"; };
	UE_CUSTOM_BIND_MEMBERS(FText, Pattern, Arguments);

	using FTextArgumentPair = TPair<FString, FFormatArgumentValue>;
	using FTextArgumentPairArray = TArray<FTextArgumentPair>;

	const TMemberSerializer<FTextFormat> PatternSerializer;
	const TMemberSerializer<FTextArgumentPairArray> ArgumentsSerializer;

	FTextNamedFormatBinding(TPropertySpecifier<NumMembers>& Spec)
	: PatternSerializer(Spec, MakeArrayView(&MemberIds[M::Pattern], 1))
	, ArgumentsSerializer(Spec, MakeArrayView(&MemberIds[M::Arguments], 1))
	{
		Spec.Members[M::Pattern]	= PatternSerializer.SpecMember();
		Spec.Members[M::Arguments]	= ArgumentsSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::Pattern], PatternSerializer.SaveMember(FTextPersistence::GetFormatPattern(Src), Ctx));

		const FFormatNamedArguments NamedArguments = FTextPersistence::GetFormatArguments(Src);
		FTextArgumentPairArray Pairs;
		Pairs.Reserve(NamedArguments.Num());
		for (const FTextArgumentPair& Argument : NamedArguments)
		{
			Pairs.Emplace(Argument.Key, Argument.Value);
		}
		Dst.Add(MemberIds[M::Arguments], ArgumentsSerializer.SaveMember(Pairs, Ctx));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FTextFormat LoadedPattern;
		FTextArgumentPairArray LoadedPairs;
		PatternSerializer.LoadMember(LoadedPattern, Members);
		ArgumentsSerializer.LoadMember(LoadedPairs, Members);

		FFormatNamedArguments NamedArguments;
		for (FTextArgumentPair& Pair : LoadedPairs)
		{
			NamedArguments.Add(MoveTemp(Pair.Key), MoveTemp(Pair.Value));
		}
		Dst = FTextPersistence::ConstructNamedFormat(MoveTemp(LoadedPattern), MoveTemp(NamedArguments));
	}
};

// FText payload for ETextPersistenceKind::OrderedFormat.
struct FTextOrderedFormatBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextOrderedFormat"; };
	UE_CUSTOM_BIND_MEMBERS(FText, Pattern, Arguments);

	const TMemberSerializer<FTextFormat> PatternSerializer;
	const TMemberSerializer<FFormatOrderedArguments> ArgumentsSerializer;

	FTextOrderedFormatBinding(TPropertySpecifier<NumMembers>& Spec)
	: PatternSerializer(Spec, MakeArrayView(&MemberIds[M::Pattern], 1))
	, ArgumentsSerializer(Spec, MakeArrayView(&MemberIds[M::Arguments], 1))
	{
		Spec.Members[M::Pattern]	= PatternSerializer.SpecMember();
		Spec.Members[M::Arguments]	= ArgumentsSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::Pattern], PatternSerializer.SaveMember(FTextPersistence::GetFormatPattern(Src), Ctx));
		Dst.Add(MemberIds[M::Arguments], ArgumentsSerializer.SaveMember(FTextPersistence::GetOrderedArguments(Src), Ctx));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FTextFormat LoadedPattern;
		FFormatOrderedArguments LoadedArguments;
		PatternSerializer.LoadMember(LoadedPattern, Members);
		ArgumentsSerializer.LoadMember(LoadedArguments, Members);
		Dst = FTextPersistence::ConstructOrderedFormat(MoveTemp(LoadedPattern), MoveTemp(LoadedArguments));
	}
};

// Shared base for the ETextPersistenceKind::AsNumber and AsPercent payloads.
template <typename DerivedBinding>
struct TTextNumericBinding : FTextBindingBase
{
	static constexpr EMemberPresence Occupancy = EMemberPresence::AllowSparse;
	UE_CUSTOM_BIND_MEMBERS(FText, SourceValue, CultureName, Options);

	const TMemberSerializer<FFormatArgumentValue> SourceValueSerializer;
	const TMemberSerializer<FString> CultureNameSerializer;
	const TMemberSerializer<FNumberFormattingOptions> OptionsSerializer;

	TTextNumericBinding(TPropertySpecifier<NumMembers>& Spec)
	: SourceValueSerializer(Spec, MakeArrayView(&MemberIds[M::SourceValue], 1))
	, CultureNameSerializer(Spec, MakeArrayView(&MemberIds[M::CultureName], 1))
	, OptionsSerializer(Spec, MakeArrayView(&MemberIds[M::Options], 1))
	{
		Spec.Members[M::SourceValue]	= SourceValueSerializer.SpecMember();
		Spec.Members[M::CultureName]	= CultureNameSerializer.SpecMember();
		Spec.Members[M::Options]		= OptionsSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::SourceValue], SourceValueSerializer.SaveMember(FTextPersistence::GetNumericSourceValue(Src), Ctx));
		Dst.Add(MemberIds[M::CultureName], CultureNameSerializer.SaveMember(FTextPersistence::GetNumericCultureName(Src), Ctx));
		if (const FNumberFormattingOptions* SourceOptions = FTextPersistence::GetNumericOptions(Src))
		{
			Dst.Add(MemberIds[M::Options], OptionsSerializer.SaveMember(*SourceOptions, Ctx));
		}
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FFormatArgumentValue Value;
		FString LoadedCultureName;
		SourceValueSerializer.LoadMember(Value, Members);
		CultureNameSerializer.LoadMember(LoadedCultureName, Members);

		FNumberFormattingOptions LoadedOptions;
		const bool bHasOptions = Members.HasMore() && Members.PeekName() == MemberIds[M::Options];
		if (bHasOptions)
		{
			OptionsSerializer.LoadMember(LoadedOptions, Members);
		}
		Dst = static_cast<const DerivedBinding*>(this)->Construct(Value, bHasOptions ? &LoadedOptions : nullptr, LoadedCultureName);
	}
};

// FText payload for ETextPersistenceKind::AsNumber.
struct FTextAsNumberBinding : TTextNumericBinding<FTextAsNumberBinding>
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextAsNumber"; };
	using TTextNumericBinding<FTextAsNumberBinding>::TTextNumericBinding;

	FText Construct(const FFormatArgumentValue& Value, const FNumberFormattingOptions* NumericOptions, const FString& NumericCultureName) const
	{
		return FTextPersistence::ConstructAsNumber(Value, NumericOptions, NumericCultureName);
	}
};

// FText payload for ETextPersistenceKind::AsPercent.
struct FTextAsPercentBinding : TTextNumericBinding<FTextAsPercentBinding>
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextAsPercent"; };
	using TTextNumericBinding<FTextAsPercentBinding>::TTextNumericBinding;

	FText Construct(const FFormatArgumentValue& Value, const FNumberFormattingOptions* NumericOptions, const FString& NumericCultureName) const
	{
		return FTextPersistence::ConstructAsPercent(Value, NumericOptions, NumericCultureName);
	}
};

// FText payload for ETextPersistenceKind::AsCurrency.
struct FTextAsCurrencyBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextAsCurrency"; };
	static constexpr EMemberPresence Occupancy = EMemberPresence::AllowSparse;
	UE_CUSTOM_BIND_MEMBERS(FText, SourceValue, CultureName, CurrencyCode, Options);

	const TMemberSerializer<FFormatArgumentValue> SourceValueSerializer;
	const TMemberSerializer<FString> StringSerializer;
	const TMemberSerializer<FNumberFormattingOptions> OptionsSerializer;

	FTextAsCurrencyBinding(TPropertySpecifier<NumMembers>& Spec)
	: SourceValueSerializer(Spec, MakeArrayView(&MemberIds[M::SourceValue], 1))
	, StringSerializer(Spec, { MemberIds[M::CultureName], MemberIds[M::CurrencyCode] })
	, OptionsSerializer(Spec, MakeArrayView(&MemberIds[M::Options], 1))
	{
		Spec.Members[M::SourceValue]	= SourceValueSerializer.SpecMember();
		Spec.Members[M::CultureName]	= StringSerializer.SpecMember();
		Spec.Members[M::CurrencyCode]	= StringSerializer.SpecMember();
		Spec.Members[M::Options]		= OptionsSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::SourceValue], SourceValueSerializer.SaveMember(FTextPersistence::GetNumericSourceValue(Src), Ctx));
		Dst.Add(MemberIds[M::CultureName], StringSerializer.SaveMember(FTextPersistence::GetNumericCultureName(Src), Ctx));
		Dst.Add(MemberIds[M::CurrencyCode], StringSerializer.SaveMember(FTextPersistence::GetCurrencyCode(Src), Ctx));
		if (const FNumberFormattingOptions* SourceOptions = FTextPersistence::GetNumericOptions(Src))
		{
			Dst.Add(MemberIds[M::Options], OptionsSerializer.SaveMember(*SourceOptions, Ctx));
		}
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FFormatArgumentValue Value;
		FString LoadedCultureName;
		FString LoadedCurrencyCode;
		SourceValueSerializer.LoadMember(Value, Members);
		StringSerializer.LoadMember(LoadedCultureName, Members);
		StringSerializer.LoadMember(LoadedCurrencyCode, Members);

		FNumberFormattingOptions LoadedOptions;
		const bool bHasOptions = Members.HasMore() && Members.PeekName() == MemberIds[M::Options];
		if (bHasOptions)
		{
			OptionsSerializer.LoadMember(LoadedOptions, Members);
		}
		Dst = FTextPersistence::ConstructAsCurrency(Value, LoadedCurrencyCode, bHasOptions ? &LoadedOptions : nullptr, LoadedCultureName);
	}
};

// FText payload for ETextPersistenceKind::AsDate.
struct FTextAsDateBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextAsDate"; };
	UE_CUSTOM_BIND_MEMBERS(FText, DateTimeTicks, DateStyle, TimeZone, CultureName);

	const TMemberSerializer<FString> StringSerializer;

	FTextAsDateBinding(TPropertySpecifier<NumMembers>& Spec)
	: StringSerializer(Spec, { MemberIds[M::TimeZone], MemberIds[M::CultureName] })
	{
		Spec.Members[M::DateTimeTicks]	= Specify<int64>();
		Spec.Members[M::DateStyle]		= Specify<int8>();
		Spec.Members[M::TimeZone]		= StringSerializer.SpecMember();
		Spec.Members[M::CultureName]	= StringSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::DateTimeTicks], FTextPersistence::GetSourceDateTime(Src).GetTicks());
		Dst.Add(MemberIds[M::DateStyle], FTextPersistence::GetDateStyle(Src));
		Dst.Add(MemberIds[M::TimeZone], StringSerializer.SaveMember(FTextPersistence::GetTimeZone(Src), Ctx));
		Dst.Add(MemberIds[M::CultureName], StringSerializer.SaveMember(FTextPersistence::GetDateTimeCultureName(Src), Ctx));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		const int64 LoadedTicks = Members.GrabLeaf().As<int64>();
		const int8 LoadedDateStyle = Members.GrabLeaf().As<int8>();
		FString LoadedTimeZone;
		FString LoadedCultureName;
		StringSerializer.LoadMember(LoadedTimeZone, Members);
		StringSerializer.LoadMember(LoadedCultureName, Members);
		Dst = FTextPersistence::ConstructAsDate(FDateTime(LoadedTicks), LoadedDateStyle, LoadedTimeZone, LoadedCultureName);
	}
};

// FText payload for ETextPersistenceKind::AsTime.
struct FTextAsTimeBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextAsTime"; };
	UE_CUSTOM_BIND_MEMBERS(FText, DateTimeTicks, TimeStyle, TimeZone, CultureName);

	const TMemberSerializer<FString> StringSerializer;
	
	FTextAsTimeBinding(TPropertySpecifier<NumMembers>& Spec)
	: StringSerializer(Spec, { MemberIds[M::TimeZone], MemberIds[M::CultureName] })
	{
		Spec.Members[M::DateTimeTicks]	= Specify<int64>();
		Spec.Members[M::TimeStyle]		= Specify<int8>();
		Spec.Members[M::TimeZone]		= StringSerializer.SpecMember();
		Spec.Members[M::CultureName]	= StringSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::DateTimeTicks], FTextPersistence::GetSourceDateTime(Src).GetTicks());
		Dst.Add(MemberIds[M::TimeStyle], FTextPersistence::GetTimeStyle(Src));
		Dst.Add(MemberIds[M::TimeZone], StringSerializer.SaveMember(FTextPersistence::GetTimeZone(Src), Ctx));
		Dst.Add(MemberIds[M::CultureName], StringSerializer.SaveMember(FTextPersistence::GetDateTimeCultureName(Src), Ctx));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		const int64 LoadedTicks = Members.GrabLeaf().As<int64>();
		const int8 LoadedTimeStyle = Members.GrabLeaf().As<int8>();
		FString LoadedTimeZone;
		FString LoadedCultureName;
		StringSerializer.LoadMember(LoadedTimeZone, Members);
		StringSerializer.LoadMember(LoadedCultureName, Members);
		Dst = FTextPersistence::ConstructAsTime(FDateTime(LoadedTicks), LoadedTimeStyle, LoadedTimeZone, LoadedCultureName);
	}
};

// FText payload for ETextPersistenceKind::AsDateTime.
struct FTextAsDateTimeBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextAsDateTime"; };
	static constexpr EMemberPresence Occupancy = EMemberPresence::AllowSparse;
	UE_CUSTOM_BIND_MEMBERS(FText, DateTimeTicks, DateStyle, TimeStyle, TimeZone, CultureName, CustomPattern);

	const TMemberSerializer<FString> StringSerializer;
	
	FTextAsDateTimeBinding(TPropertySpecifier<NumMembers>& Spec)
	: StringSerializer(Spec, { MemberIds[M::TimeZone], MemberIds[M::CultureName], MemberIds[M::CustomPattern] })
	{
		Spec.Members[M::DateTimeTicks]	= Specify<int64>();
		Spec.Members[M::DateStyle]		= Specify<int8>();
		Spec.Members[M::TimeStyle]		= Specify<int8>();
		Spec.Members[M::TimeZone]		= StringSerializer.SpecMember();
		Spec.Members[M::CultureName]	= StringSerializer.SpecMember();
		Spec.Members[M::CustomPattern]	= StringSerializer.SpecMember();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::DateTimeTicks], FTextPersistence::GetSourceDateTime(Src).GetTicks());
		Dst.Add(MemberIds[M::DateStyle], FTextPersistence::GetDateStyle(Src));
		Dst.Add(MemberIds[M::TimeStyle], FTextPersistence::GetTimeStyle(Src));
		Dst.Add(MemberIds[M::TimeZone], StringSerializer.SaveMember(FTextPersistence::GetTimeZone(Src), Ctx));
		Dst.Add(MemberIds[M::CultureName], StringSerializer.SaveMember(FTextPersistence::GetDateTimeCultureName(Src), Ctx));
		if (const FString& SourceCustomPattern = FTextPersistence::GetCustomPattern(Src); !SourceCustomPattern.IsEmpty())
		{
			Dst.Add(MemberIds[M::CustomPattern], StringSerializer.SaveMember(SourceCustomPattern, Ctx));
		}
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		const int64 LoadedTicks = Members.GrabLeaf().As<int64>();
		const int8 LoadedDateStyle = Members.GrabLeaf().As<int8>();
		const int8 LoadedTimeStyle = Members.GrabLeaf().As<int8>();
		FString LoadedTimeZone;
		FString LoadedCultureName;
		StringSerializer.LoadMember(LoadedTimeZone, Members);
		StringSerializer.LoadMember(LoadedCultureName, Members);

		FString LoadedCustomPattern;
		if (Members.HasMore() && Members.PeekName() == MemberIds[M::CustomPattern])
		{
			StringSerializer.LoadMember(LoadedCustomPattern, Members);
		}
		Dst = FTextPersistence::ConstructAsDateTime(FDateTime(LoadedTicks), LoadedDateStyle, LoadedTimeStyle, LoadedCustomPattern, LoadedTimeZone, LoadedCultureName);
	}
};

// FText payload for ETextPersistenceKind::Transform.
struct FTextTransformBinding : FTextBindingBase
{
	struct FCustomTypename { inline static constexpr std::string_view DeclName = "TextTransform"; };
	UE_CUSTOM_BIND_MEMBERS(FText, SourceText, TransformType);
	
	const TMemberSerializer<FText> SourceTextSerializer;

	FTextTransformBinding(TPropertySpecifier<NumMembers>& Spec)
	: SourceTextSerializer(Spec, MakeArrayView(&MemberIds[M::SourceText], 1))
	{
		Spec.Members[M::SourceText]		= SourceTextSerializer.SpecMember();
		Spec.Members[M::TransformType]	= Specify<uint8>();
	}

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
	{
		Dst.Add(MemberIds[M::SourceText], SourceTextSerializer.SaveMember(FTextPersistence::GetTransformSourceText(Src), Ctx));
		Dst.Add(MemberIds[M::TransformType], FTextPersistence::GetTransformType(Src));
	}

	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		FMemberLoader Members(Src);
		FText LoadedSourceText;
		SourceTextSerializer.LoadMember(LoadedSourceText, Members);
		const uint8 LoadedTransformType = Members.GrabLeaf().As<uint8>();
		Dst = FTextPersistence::ConstructTransform(MoveTemp(LoadedSourceText), LoadedTransformType);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Top-level FText binding: dispatches to the per-kind payloads above by ETextPersistenceKind.
struct FTextBinding : FTextBindingBase
{
	UE_CUSTOM_BIND_MEMBERS(FText, Payload);
	FBindId PayloadIds[(int32)ETextPersistenceKind::Count] = {};

	FTextBinding(TPropertySpecifier<NumMembers>& Spec);

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const;
	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
};

} // namespace UE::Ness
