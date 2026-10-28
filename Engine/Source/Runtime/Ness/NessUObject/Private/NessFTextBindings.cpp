// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessFTextBindings.h"

#include "NessBuild.h"
#include "NessBindCtti.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "Algo/Find.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextKey.h"
#include "Internationalization/TextPersistence.h"
#include "Misc/DateTime.h"
#include "UObject/TextProperty.h"

NESS_REFLECT_ENUM(, ERoundingMode, HalfToEven, HalfFromZero, HalfToZero, FromZero, ToZero, ToNegativeInfinity, ToPositiveInfinity);
NESS_REFLECT_STRUCT(, FNumberFormattingOptions, void, AlwaysSign, UseGrouping, IndicateNearlyInteger, RoundingMode, MinimumIntegralDigits, MaximumIntegralDigits, MinimumFractionalDigits, MaximumFractionalDigits);

namespace Ness::UE
{

struct FFormatArgumentValueBinding;
struct FTextFormatBinding;
struct FTextIdBinding;
struct FTextKeyBinding;

} // namespace Ness::UE
namespace Ness
{
inline FScopeId GetUEModule(TTypename<ERoundingMode>)				{ return Ness::UE::GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FNumberFormattingOptions>)	{ return Ness::UE::GUEIds.Scopes.CoreUObject; }
} // namespace Ness
namespace Ness::UE
{

inline FStructId NameStruct(TUEId<FTextId>)					{ return FUEIds::IndexStruct(GUEIds.Scopes.CoreUObject, "TextId"); }
inline FStructId NameStruct(TUEId<FTextFormat>)				{ return FUEIds::IndexStruct(GUEIds.Scopes.CoreUObject, "TextFormat"); }
inline FStructId NameStruct(TUEId<FFormatArgumentValue>)	{ return FUEIds::IndexStruct(GUEIds.Scopes.CoreUObject, "FormatArgumentValue"); }

} // namespace Ness::UE
namespace Ness
{
template<> struct TRangeBind<FTextKey> { using Type = Ness::UE::FTextKeyBinding; };
template<> struct TCustomBind<FTextId> { using Type = Ness::UE::FTextIdBinding; };
template<> struct TCustomBind<FTextFormat> { using Type = Ness::UE::FTextFormatBinding; };
template<> struct TCustomBind<FFormatArgumentValue> { using Type = Ness::UE::FFormatArgumentValueBinding; };

template<> struct TOccupancyOf<FTextId> : FRequireAll {};
template<> struct TOccupancyOf<FTextFormat> : FRequireAll {};
} // namespace Ness
namespace Ness::UE
{

////////////////////////////////////////////////////////////////////////////////////////////////

// Ids for per-kind bindings
class FTextKindIds
{
	TStaticArray<FStructId, (int32)ETextPersistenceKind::Count> Ids;

	static FStructId IndexUObjectStruct(FAnsiStringView Name)
	{
		FTypenameId Typename(FUEIds::IndexTypename(Name));
		return FUEIds::IndexStruct({GUEIds.Scopes.CoreUObject, Typename});
	}

	FTextKindIds()
	{
		Ids[(int32)ETextPersistenceKind::CultureInvariant]	= IndexUObjectStruct("TextInvariant");
		Ids[(int32)ETextPersistenceKind::Localized]			= IndexUObjectStruct("TextLocalized");
		Ids[(int32)ETextPersistenceKind::StringTableEntry]	= IndexUObjectStruct("TextStringTable");
		Ids[(int32)ETextPersistenceKind::NamedFormat]		= IndexUObjectStruct("TextNamedFormat");
		Ids[(int32)ETextPersistenceKind::OrderedFormat]		= IndexUObjectStruct("TextOrderedFormat");
		Ids[(int32)ETextPersistenceKind::ArgumentFormat]	= Ids[(int32)ETextPersistenceKind::NamedFormat];
		Ids[(int32)ETextPersistenceKind::AsNumber]			= IndexUObjectStruct("TextAsNumber");
		Ids[(int32)ETextPersistenceKind::AsPercent]			= IndexUObjectStruct("TextAsPercent");
		Ids[(int32)ETextPersistenceKind::AsCurrency]		= IndexUObjectStruct("TextAsCurrency");
		Ids[(int32)ETextPersistenceKind::AsDate]			= IndexUObjectStruct("TextAsDate");
		Ids[(int32)ETextPersistenceKind::AsTime]			= IndexUObjectStruct("TextAsTime");
		Ids[(int32)ETextPersistenceKind::AsDateTime]		= IndexUObjectStruct("TextAsDateTime");
		Ids[(int32)ETextPersistenceKind::Transform]			= IndexUObjectStruct("TextTransform");
		
		for (int32 Idx = 0; Idx < Ids.Num(); ++Idx)
		{
			checkf(Ids[Idx] != FStructId{}, TEXT("Missing struct typename for ETextPersistenceKind %d"), Idx);
		}
	}

public:
	static const FTextKindIds& Get()
	{
		static FTextKindIds Cache;
		return Cache;
	}

	FDualStructId operator[](ETextPersistenceKind Kind) const
	{
		return FDualStructId(Ids[(int32)Kind]);
	}
};

////////////////////////////////////////////////////////////////////////////////////////////////
// FTextKeyBinding, FTextIdBinding, FTextFormatBinding, FFormatArgumentValueBinding member bindings used across different FText payloads

// Member serializer for FTextKey; used by the Localized (via FTextId) and StringTable payloads.
struct FTextKeyBinding : TStringBinding<FString>
{
	using TStringBinding<FString>::TStringBinding;
	inline static constexpr std::string_view RangeBindName = "TextKey";

	virtual void SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const override
	{
		const FString Str = static_cast<const FTextKey*>(Range)->ToString();
		TStringBinding<FString>::SaveLeaves(&Str, Out);
	}

	virtual void LoadLeaves(void* Range, FLeafRangeLoadView Items) const override
	{
		FString Str;
		TStringBinding<FString>::LoadLeaves(&Str, Items);
		*static_cast<FTextKey*>(Range) = FTextKey(Str);
	}

	virtual bool DiffLeaves(const void* RangeA, const void* RangeB) const override
	{
		return *static_cast<const FTextKey*>(RangeA) != *static_cast<const FTextKey*>(RangeB);
	}
};

// Member serializer for FTextId (namespace + key); used by the Localized payload.
struct FTextIdBinding : ICustomBinding
{
	UE_CUSTOM_BIND_MEMBERS(FTextId, Namespace, Key);
	const TMemberSerializer<FTextKey> TextKeySerializer;

	FTextIdBinding(TPropertySpecifier<NumMembers>& Spec)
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

	FTextFormatBinding(TPropertySpecifier<NumMembers>& Spec)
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

	FFormatArgumentValueBinding(TPropertySpecifier<NumMembers>& Spec)
	: TextBindId(GUEIds.Structs.Text)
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
// FTextBindingBase and the per-kind payload bindings FTextBinding dispatches to

bool FTextBindingBase::Diff(const FText& A, const FText& B, const FBindContext&)
{
	return !FTextProperty::Identical_Implementation(A, B, 0);
}

FDualStructId FTextBindingBase::KindToStruct(ETextPersistenceKind Kind)
{
	return FTextKindIds::Get()[Kind];
}

template<ETextPersistenceKind Kind>
struct TTextBindingBase : FTextBindingBase
{
	static FDualStructId GetAlternateId() { return KindToStruct(Kind); }
};

struct FTextInvariantBinding : TTextBindingBase<ETextPersistenceKind::CultureInvariant>
{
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

struct FTextLocalizedBinding : TTextBindingBase<ETextPersistenceKind::Localized>
{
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

struct FTextStringTableBinding : TTextBindingBase<ETextPersistenceKind::StringTableEntry>
{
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

struct FTextNamedFormatBinding : TTextBindingBase<ETextPersistenceKind::NamedFormat>
{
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

struct FTextOrderedFormatBinding : TTextBindingBase<ETextPersistenceKind::OrderedFormat>
{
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

// Binding for ETextPersistenceKind::AsNumber and AsPercent
template <ETextPersistenceKind Kind>
struct TTextNumericBinding : TTextBindingBase<Kind>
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
		Dst = Construct(Value, bHasOptions ? &LoadedOptions : nullptr, LoadedCultureName);
	}

	static FText Construct(const FFormatArgumentValue& Value, const FNumberFormattingOptions* Options, const FString& Culture)
	requires (Kind == ETextPersistenceKind::AsNumber)
	{
		return FTextPersistence::ConstructAsNumber(Value, Options, Culture);
	}

	static FText Construct(const FFormatArgumentValue& Value, const FNumberFormattingOptions* Options, const FString& Culture)
	requires (Kind == ETextPersistenceKind::AsPercent)
	{
		return FTextPersistence::ConstructAsPercent(Value, Options, Culture);
	}
};
using FTextAsNumberBinding = TTextNumericBinding<ETextPersistenceKind::AsNumber>;
using FTextAsPercentBinding = TTextNumericBinding<ETextPersistenceKind::AsPercent>;

struct FTextAsCurrencyBinding : TTextBindingBase<ETextPersistenceKind::AsCurrency>
{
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

struct FTextAsDateBinding : TTextBindingBase<ETextPersistenceKind::AsDate>
{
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

struct FTextAsTimeBinding : TTextBindingBase<ETextPersistenceKind::AsTime>
{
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

struct FTextAsDateTimeBinding : TTextBindingBase<ETextPersistenceKind::AsDateTime>
{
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

struct FTextTransformBinding : TTextBindingBase<ETextPersistenceKind::Transform>
{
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

FTextBinding::FTextBinding(TPropertySpecifier<NumMembers>& Spec)
: KindIds(FTextKindIds::Get())
{
	Spec.Members[M::Payload] = SpecDynamicStruct;
}

void FTextBinding::Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const
{
	FBindId PayloadId = KindIds[FTextPersistence::GetKind(Src)];
	Dst.AddStruct(MemberIds[M::Payload], PayloadId, SaveStruct(&Src, PayloadId, Ctx));
}

void FTextBinding::Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	if (Method == ECustomLoadMethod::Construct)
	{
		::new (&Dst) FText();
	}

	// The payload's own schema id selects the per-kind binding, which reconstructs the FText in place.
	LoadSoleStruct(&Dst, Src);
}

////////////////////////////////////////////////////////////////////////////////////////////////

struct FTextBindings
{
	TScopedEnumDeclaration<ERoundingMode, EEnumMode::Flat, FDefaultRuntime> RoundingMode;
	TScopedStructBinding<FNumberFormattingOptions, FDefaultRuntime> NumberFormattingOptions;
	TScopedStructBinding<FText, FDefaultRuntime> Text{GUEIds.Structs.Text};
	TScopedStructBinding<FTextId, FDefaultRuntime> TextId;
	TScopedStructBinding<FTextFormat, FDefaultRuntime> TextFormat;
	TScopedStructBinding<FFormatArgumentValue, FDefaultRuntime> FormatArgumentValue;
	TScopedStructBinding<FTextNamedFormatBinding::FTextArgumentPair, FDefaultRuntime, TPairBinding<FString, FFormatArgumentValue>> TextArgumentPair;
	TScopedStructBinding<FText, FDefaultRuntime, FTextInvariantBinding> TextInvariant;
	TScopedStructBinding<FText, FDefaultRuntime, FTextLocalizedBinding> TextLocalized;
	TScopedStructBinding<FText, FDefaultRuntime, FTextStringTableBinding> TextStringTable;
	TScopedStructBinding<FText, FDefaultRuntime, FTextNamedFormatBinding> TextNamedFormat;
	TScopedStructBinding<FText, FDefaultRuntime, FTextOrderedFormatBinding> TextOrderedFormat;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsNumberBinding> TextAsNumber;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsPercentBinding> TextAsPercent;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsCurrencyBinding> TextAsCurrency;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsDateBinding> TextAsDate;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsTimeBinding> TextAsTime;
	TScopedStructBinding<FText, FDefaultRuntime, FTextAsDateTimeBinding> TextAsDateTime;
	TScopedStructBinding<FText, FDefaultRuntime, FTextTransformBinding> TextTransform;
};

TPimplPtr<FTextBindings> BindTextTypes()
{
	return MakePimpl<FTextBindings>();
}

} // namespace Ness::UE
