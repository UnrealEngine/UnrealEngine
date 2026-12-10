// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindUE.h"
#include "NessBindChoice.h"
#include "NessUObjectMacrosInternal.h"
#include "Algo/Find.h"
#include "Internationalization/Text.h"
#include "Internationalization/TextKey.h"
#include "Internationalization/TextPersistence.h"
#include "Misc/DateTime.h"
#include "UObject/TextProperty.h"

namespace Ness::UE
{

UE_NESS_BIND_FLAT_ENUM(, ERoundingMode, HalfToEven, HalfFromZero, HalfToZero, FromZero, ToZero, ToNegativeInfinity, ToPositiveInfinity);

struct FNumberFormattingOptionsSerializer
{
UE_NESS_LIST_MEMBERS(FNumberFormattingOptions, AlwaysSign, UseGrouping, IndicateNearlyInteger, RoundingMode, MinimumIntegralDigits, MaximumIntegralDigits, MinimumFractionalDigits, MaximumFractionalDigits)
};
UE_NESS_BIND_SPARSE_STRUCT(FNumberFormattingOptionsSerializer);

// Namespace and key, used by the Localized kind
struct FTextIdSerializer
{
	struct FLoadState { FTextKey Namespace; FTextKey Key; };

UE_NESS_BEGIN_MEMBERS_WITH(FTextId, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(Namespace, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(Key, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	static bool Diff(Namespace, FDiffScope& Op)								{ return Op.A.GetNamespace() != Op.B.GetNamespace(); }
	static bool Diff(Key, FDiffScope& Op)									{ return Op.A.GetKey() != Op.B.GetKey(); }
	static void Save(Namespace, TOutRange<char8_t> Out, FSaveScope& Op)		{ SaveString(Out, Op.Src.GetNamespace().ToString()); }
	static void Save(Key, TOutRange<char8_t> Out, FSaveScope& Op)			{ SaveString(Out, Op.Src.GetKey().ToString()); }
	static void Load(Namespace, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.Namespace = FTextKey(LoadString(In)); }
	static void Load(Key, TInRange<char8_t> In, FLoadScope& Op)				{ Op.State.Key = FTextKey(LoadString(In)); }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)										{ Op.Dst = FTextId(Op.State.Namespace, Op.State.Key); }
};
UE_NESS_BIND_DENSE_STRUCT(FTextIdSerializer);

// The pattern, used by the NamedFormat and OrderedFormat kinds
struct FTextFormatSerializer
{
UE_NESS_BEGIN_MEMBERS(FTextFormat)
	UE_NESS_SYNTHETIC_MEMBER(SourceText, FText)
UE_NESS_END_MEMBERS()

	static bool Diff(SourceText, FDiffScope& Op)							{ return !Op.A.IdenticalTo(Op.B, ETextIdenticalModeFlags::DeepCompare); }
	static void Save(SourceText, TOut<FText> Out, FSaveScope& Op)			{ Out.SaveFull(Op.Src.GetSourceText()); }
	static void Load(SourceText, TIn<FText> In, FLoadScope& Op)				{ Op.Dst = FTextFormat(In.Load()); }
};
UE_NESS_BIND_DENSE_STRUCT(FTextFormatSerializer);

// Member serializer for FFormatArgumentValue; used by the format-argument and numeric-source kinds.
struct FFormatArgumentValueBinding : ICustomBinding
{
	UE_CUSTOM_BIND_MEMBERS(FFormatArgumentValue, Int, UInt, Float, Double, Gender, Text);
	const FDualStructId TextBindId;

	FFormatArgumentValueBinding(TPropertySpecifier<NumMembers>& Spec)
	: TextBindId(GIds.Structs.Text)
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
UE_NESS_BIND_CUSTOM_STRUCT(FFormatArgumentValue, FFormatArgumentValueBinding);

using FTextArgumentPair = TPair<FString, FFormatArgumentValue>;
using FTextArgumentPairBinding = TPairBinding<FString, FFormatArgumentValue>;
UE_NESS_BIND_NAMED_CUSTOM_STRUCT(FTextArgumentPairBinding);

////////////////////////////////////////////////////////////////////////////////////////////////

static bool DiffText(const FText& A, const FText& B)
{
	return !FTextProperty::Identical_Implementation(A, B, 0);
}

template<ETextPersistenceKind Kind>
struct TTextChoice;

// Base for the serializers that each bind one kind of FText using synthetic members
struct FTextChoiceBase
{
	// Optional number formatting options are saved as a range of zero or one options
	using FOptionalOptions = TMemberSpec<FNumberFormattingOptions, ESizeType::Uni>;
	using FLoadedOptions = TArray<FNumberFormattingOptions, TInlineAllocator<1>>;

	// Choices are named as structs nested in FText, e.g. /Script/CoreUObject.Text.Localized
	static FDualStructId IndexChoice(FAnsiStringView Name)
	{
		return FDualStructId(FIds::IndexStruct(IndexNestedType(GIds.Structs.Text, Name)));
	}

	static bool Diff(FAnyMember, TDiffScope<FText>& Op)
	{
		return DiffText(Op.A, Op.B);
	}

	static void SaveOptions(TOutRange<FNumberFormattingOptions> Out, const FNumberFormattingOptions* In)
	{
		Out.SaveAllDelta(MakeArrayView(In, In ? 1 : 0));
	}

	static const FNumberFormattingOptions* GetOptions(const FLoadedOptions& In)
	{
		return In.IsEmpty() ? nullptr : In.GetData();
	}
};

struct FTextInvariantSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("Invariant"); }

UE_NESS_BEGIN_MEMBERS(FText)
	UE_NESS_SYNTHETIC_MEMBER(String, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	static void Save(String, TOutRange<char8_t> Out, FSaveScope& Op)	{ SaveString(Out, FTextPersistence::GetSourceString(Op.Src)); }
	static void Load(String, TInRange<char8_t> In, FLoadScope& Op)		{ Op.Dst = FTextPersistence::ConstructCultureInvariant(LoadString(In)); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextInvariantSerializer);
template<> struct TTextChoice<ETextPersistenceKind::CultureInvariant> : FTextInvariantSerializer {};

struct FTextLocalizedSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("Localized"); }
	struct FLoadState { FTextId TextId; FString Source; uint32 Flags = 0; FString DevNotes; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(TextId, FTextId)
	UE_NESS_SYNTHETIC_MEMBER(Source, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(Flags, uint32)
	UE_NESS_EDITOR_SYNTHETIC_MEMBER(DevNotes, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	static void Save(TextId, TOut<FTextId> Out, FSaveScope& Op)			{ Out.SaveFull(FTextPersistence::GetTextId(Op.Src)); }
	static void Save(Source, TOutRange<char8_t> Out, FSaveScope& Op)	{ SaveString(Out, FTextPersistence::GetSourceString(Op.Src)); }
	static void Save(Flags, TOut<uint32> Out, FSaveScope& Op)			{ Out = FTextPersistence::GetLocalizedFlags(Op.Src); }
	static void Load(TextId, TIn<FTextId> In, FLoadScope& Op)			{ In.Load(Op.State.TextId); }
	static void Load(Source, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.Source = LoadString(In); }
	static void Load(Flags, TIn<uint32> In, FLoadScope& Op)				{ Op.State.Flags = In; }
#if WITH_EDITORONLY_DATA
	static void Save(DevNotes, TOutRange<char8_t> Out, FSaveScope& Op)	{ SaveString(Out, Op.Src.GetDevNotes()); }
	static void Load(DevNotes, TInRange<char8_t> In, FLoadScope& Op)	{ Op.State.DevNotes = LoadString(In); }
#endif

	UE_NESS_FINISH_LOAD(FLoadScope& Op)
	{
		FLoadState& In = Op.State;
#if WITH_EDITORONLY_DATA
		Op.Dst = FTextPersistence::ConstructLocalizedWithNotes(MoveTemp(In.Source), In.TextId.GetNamespace(), In.TextId.GetKey(), MoveTemp(In.DevNotes), In.Flags);
#else
		Op.Dst = FTextPersistence::ConstructLocalized(MoveTemp(In.Source), In.TextId.GetNamespace(), In.TextId.GetKey(), In.Flags);
#endif
	}
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextLocalizedSerializer);
template<> struct TTextChoice<ETextPersistenceKind::Localized> : FTextLocalizedSerializer {};

struct FTextStringTableSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("StringTable"); }
	struct FIdAndKey { FName TableId; FTextKey Key; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FIdAndKey, FIdAndKey)
	UE_NESS_SYNTHETIC_MEMBER(TableId, FName)
	UE_NESS_SYNTHETIC_MEMBER(Key, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	UE_NESS_PREPARE_SAVE(const FText& Src, const FSaveContext&)
	{
		FIdAndKey Out;
		FTextPersistence::GetStringTableIdAndKey(Src, Out.TableId, Out.Key);
		return Out;
	}

	static void Save(TableId, TOut<FName> Out, FSaveScope& Op)			{ Out.SaveFull(Op.State.TableId); }
	static void Save(Key, TOutRange<char8_t> Out, FSaveScope& Op)		{ SaveString(Out, Op.State.Key.ToString()); }
	static void Load(TableId, TIn<FName> In, FLoadScope& Op)			{ In.Load(Op.State.TableId); }
	static void Load(Key, TInRange<char8_t> In, FLoadScope& Op)			{ Op.State.Key = FTextKey(LoadString(In)); }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)									{ Op.Dst = FTextPersistence::ConstructStringTable(Op.State.TableId, Op.State.Key); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextStringTableSerializer);
template<> struct TTextChoice<ETextPersistenceKind::StringTableEntry> : FTextStringTableSerializer {};

struct FTextNamedFormatSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("NamedFormat"); }
	struct FLoadState { FTextFormat Pattern; FFormatNamedArguments Arguments; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(Pattern, FTextFormat)
	UE_NESS_SYNTHETIC_MEMBER(Arguments, TDefaultRange<FTextArgumentPair>)
UE_NESS_END_MEMBERS()

	static void Save(Pattern, TOut<FTextFormat> Out, FSaveScope& Op)				{ Out.SaveFull(FTextPersistence::GetFormatPattern(Op.Src)); }
	static void Save(Arguments, TOutRange<FTextArgumentPair> Out, FSaveScope& Op)	{ Out.SaveAllFull(FTextPersistence::GetFormatArguments(Op.Src)); }
	static void Load(Pattern, TIn<FTextFormat> In, FLoadScope& Op)					{ In.Load(Op.State.Pattern); }
	static void Load(Arguments, TInRange<FTextArgumentPair> In, FLoadScope& Op)
	{
		if (!In.IsEmpty())
		{
			for (TIn<FTextArgumentPair> Item : In)
			{
				FTextArgumentPair Pair = Item.Load();
				Op.State.Arguments.Add(MoveTemp(Pair.Key), MoveTemp(Pair.Value));
			}
		}
	}
	UE_NESS_FINISH_LOAD(FLoadScope& Op)												{ Op.Dst = FTextPersistence::ConstructNamedFormat(MoveTemp(Op.State.Pattern), MoveTemp(Op.State.Arguments)); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextNamedFormatSerializer);
template<> struct TTextChoice<ETextPersistenceKind::NamedFormat> : FTextNamedFormatSerializer {};
template<> struct TTextChoice<ETextPersistenceKind::ArgumentFormat> : FTextNamedFormatSerializer {}; // Saved as NamedFormat

struct FTextOrderedFormatSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("OrderedFormat"); }
	struct FLoadState { FTextFormat Pattern; FFormatOrderedArguments Arguments; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(Pattern, FTextFormat)
	UE_NESS_SYNTHETIC_MEMBER(Arguments, TDefaultRange<FFormatArgumentValue>)
UE_NESS_END_MEMBERS()

	static void Save(Pattern, TOut<FTextFormat> Out, FSaveScope& Op)					{ Out.SaveFull(FTextPersistence::GetFormatPattern(Op.Src)); }
	static void Save(Arguments, TOutRange<FFormatArgumentValue> Out, FSaveScope& Op)	{ Out.SaveAllFull(FTextPersistence::GetOrderedArguments(Op.Src)); }
	static void Load(Pattern, TIn<FTextFormat> In, FLoadScope& Op)						{ In.Load(Op.State.Pattern); }
	static void Load(Arguments, TInRange<FFormatArgumentValue> In, FLoadScope& Op)		{ In.LoadAll(Op.State.Arguments); }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)													{ Op.Dst = FTextPersistence::ConstructOrderedFormat(MoveTemp(Op.State.Pattern), MoveTemp(Op.State.Arguments)); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextOrderedFormatSerializer);
template<> struct TTextChoice<ETextPersistenceKind::OrderedFormat> : FTextOrderedFormatSerializer {};

// Serializer for both ETextPersistenceKind::AsNumber and AsPercent
template<ETextPersistenceKind Kind>
struct TTextNumericSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice(Kind == ETextPersistenceKind::AsNumber ? "AsNumber" : "AsPercent"); }
	struct FLoadState { FFormatArgumentValue SourceValue; FString CultureName; FLoadedOptions Options; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(SourceValue, FFormatArgumentValue)
	UE_NESS_SYNTHETIC_MEMBER(CultureName, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(Options, FOptionalOptions)
UE_NESS_END_MEMBERS()

	static void Save(SourceValue, TOut<FFormatArgumentValue> Out, FSaveScope& Op)		{ Out.SaveFull(FTextPersistence::GetNumericSourceValue(Op.Src)); }
	static void Save(CultureName, TOutRange<char8_t> Out, FSaveScope& Op)				{ SaveString(Out, FTextPersistence::GetNumericCultureName(Op.Src)); }
	static void Save(Options, TOutRange<FNumberFormattingOptions> Out, FSaveScope& Op)	{ SaveOptions(Out, FTextPersistence::GetNumericOptions(Op.Src)); }
	static void Load(SourceValue, TIn<FFormatArgumentValue> In, FLoadScope& Op)			{ In.Load(Op.State.SourceValue); }
	static void Load(CultureName, TInRange<char8_t> In, FLoadScope& Op)					{ Op.State.CultureName = LoadString(In); }
	static void Load(Options, TInRange<FNumberFormattingOptions> In, FLoadScope& Op)	{ In.LoadAll(Op.State.Options); }

	UE_NESS_FINISH_LOAD(FLoadScope& Op)
	{
		const FLoadState& In = Op.State;
		Op.Dst = Kind == ETextPersistenceKind::AsNumber	? FTextPersistence::ConstructAsNumber(In.SourceValue, GetOptions(In.Options), In.CultureName)
														: FTextPersistence::ConstructAsPercent(In.SourceValue, GetOptions(In.Options), In.CultureName);
	}
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(TTextNumericSerializer<ETextPersistenceKind::AsNumber>);
UE_NESS_BIND_NAMED_DENSE_STRUCT(TTextNumericSerializer<ETextPersistenceKind::AsPercent>);
template<> struct TTextChoice<ETextPersistenceKind::AsNumber> : TTextNumericSerializer<ETextPersistenceKind::AsNumber> {};
template<> struct TTextChoice<ETextPersistenceKind::AsPercent> : TTextNumericSerializer<ETextPersistenceKind::AsPercent> {};

struct FTextAsCurrencySerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("AsCurrency"); }
	struct FLoadState { FFormatArgumentValue SourceValue; FString CultureName; FString CurrencyCode; FLoadedOptions Options; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(SourceValue, FFormatArgumentValue)
	UE_NESS_SYNTHETIC_MEMBER(CultureName, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(CurrencyCode, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(Options, FOptionalOptions)
UE_NESS_END_MEMBERS()

	static void Save(SourceValue, TOut<FFormatArgumentValue> Out, FSaveScope& Op)		{ Out.SaveFull(FTextPersistence::GetNumericSourceValue(Op.Src)); }
	static void Save(CultureName, TOutRange<char8_t> Out, FSaveScope& Op)				{ SaveString(Out, FTextPersistence::GetNumericCultureName(Op.Src)); }
	static void Save(CurrencyCode, TOutRange<char8_t> Out, FSaveScope& Op)				{ SaveString(Out, FTextPersistence::GetCurrencyCode(Op.Src)); }
	static void Save(Options, TOutRange<FNumberFormattingOptions> Out, FSaveScope& Op)	{ SaveOptions(Out, FTextPersistence::GetNumericOptions(Op.Src)); }
	static void Load(SourceValue, TIn<FFormatArgumentValue> In, FLoadScope& Op)			{ In.Load(Op.State.SourceValue); }
	static void Load(CultureName, TInRange<char8_t> In, FLoadScope& Op)					{ Op.State.CultureName = LoadString(In); }
	static void Load(CurrencyCode, TInRange<char8_t> In, FLoadScope& Op)				{ Op.State.CurrencyCode = LoadString(In); }
	static void Load(Options, TInRange<FNumberFormattingOptions> In, FLoadScope& Op)	{ In.LoadAll(Op.State.Options); }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)													{ Op.Dst = FTextPersistence::ConstructAsCurrency(Op.State.SourceValue, Op.State.CurrencyCode, GetOptions(Op.State.Options), Op.State.CultureName); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextAsCurrencySerializer);
template<> struct TTextChoice<ETextPersistenceKind::AsCurrency> : FTextAsCurrencySerializer {};

struct FTextAsDateSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("AsDate"); }
	struct FLoadState { int64 DateTimeTicks = 0; int8 DateStyle = 0; FString TimeZone; FString CultureName; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(DateTimeTicks, int64)
	UE_NESS_SYNTHETIC_MEMBER(DateStyle, int8)
	UE_NESS_SYNTHETIC_MEMBER(TimeZone, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(CultureName, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	static void Save(DateTimeTicks, TOut<int64> Out, FSaveScope& Op)		{ Out = FTextPersistence::GetSourceDateTime(Op.Src).GetTicks(); }
	static void Save(DateStyle, TOut<int8> Out, FSaveScope& Op)				{ Out = FTextPersistence::GetDateStyle(Op.Src); }
	static void Save(TimeZone, TOutRange<char8_t> Out, FSaveScope& Op)		{ SaveString(Out, FTextPersistence::GetTimeZone(Op.Src)); }
	static void Save(CultureName, TOutRange<char8_t> Out, FSaveScope& Op)	{ SaveString(Out, FTextPersistence::GetDateTimeCultureName(Op.Src)); }
	static void Load(DateTimeTicks, TIn<int64> In, FLoadScope& Op)			{ Op.State.DateTimeTicks = In; }
	static void Load(DateStyle, TIn<int8> In, FLoadScope& Op)				{ Op.State.DateStyle = In; }
	static void Load(TimeZone, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.TimeZone = LoadString(In); }
	static void Load(CultureName, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.CultureName = LoadString(In); }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)										{ Op.Dst = FTextPersistence::ConstructAsDate(FDateTime(Op.State.DateTimeTicks), Op.State.DateStyle, Op.State.TimeZone, Op.State.CultureName); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextAsDateSerializer);
template<> struct TTextChoice<ETextPersistenceKind::AsDate> : FTextAsDateSerializer {};

struct FTextAsTimeSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("AsTime"); }
	struct FLoadState { int64 DateTimeTicks = 0; int8 TimeStyle = 0; FString TimeZone; FString CultureName; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(DateTimeTicks, int64)
	UE_NESS_SYNTHETIC_MEMBER(TimeStyle, int8)
	UE_NESS_SYNTHETIC_MEMBER(TimeZone, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(CultureName, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	static void Save(DateTimeTicks, TOut<int64> Out, FSaveScope& Op)		{ Out = FTextPersistence::GetSourceDateTime(Op.Src).GetTicks(); }
	static void Save(TimeStyle, TOut<int8> Out, FSaveScope& Op)				{ Out = FTextPersistence::GetTimeStyle(Op.Src); }
	static void Save(TimeZone, TOutRange<char8_t> Out, FSaveScope& Op)		{ SaveString(Out, FTextPersistence::GetTimeZone(Op.Src)); }
	static void Save(CultureName, TOutRange<char8_t> Out, FSaveScope& Op)	{ SaveString(Out, FTextPersistence::GetDateTimeCultureName(Op.Src)); }
	static void Load(DateTimeTicks, TIn<int64> In, FLoadScope& Op)			{ Op.State.DateTimeTicks = In; }
	static void Load(TimeStyle, TIn<int8> In, FLoadScope& Op)				{ Op.State.TimeStyle = In; }
	static void Load(TimeZone, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.TimeZone = LoadString(In); }
	static void Load(CultureName, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.CultureName = LoadString(In); }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)										{ Op.Dst = FTextPersistence::ConstructAsTime(FDateTime(Op.State.DateTimeTicks), Op.State.TimeStyle, Op.State.TimeZone, Op.State.CultureName); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextAsTimeSerializer);
template<> struct TTextChoice<ETextPersistenceKind::AsTime> : FTextAsTimeSerializer {};

struct FTextAsDateTimeSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("AsDateTime"); }
	struct FLoadState { int64 DateTimeTicks = 0; int8 DateStyle = 0; int8 TimeStyle = 0; FString TimeZone; FString CultureName; FString CustomPattern; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(DateTimeTicks, int64)
	UE_NESS_SYNTHETIC_MEMBER(DateStyle, int8)
	UE_NESS_SYNTHETIC_MEMBER(TimeStyle, int8)
	UE_NESS_SYNTHETIC_MEMBER(TimeZone, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(CultureName, TDefaultRange<char8_t>)
	UE_NESS_SYNTHETIC_MEMBER(CustomPattern, TDefaultRange<char8_t>)
UE_NESS_END_MEMBERS()

	static void Save(DateTimeTicks, TOut<int64> Out, FSaveScope& Op)			{ Out = FTextPersistence::GetSourceDateTime(Op.Src).GetTicks(); }
	static void Save(DateStyle, TOut<int8> Out, FSaveScope& Op)					{ Out = FTextPersistence::GetDateStyle(Op.Src); }
	static void Save(TimeStyle, TOut<int8> Out, FSaveScope& Op)					{ Out = FTextPersistence::GetTimeStyle(Op.Src); }
	static void Save(TimeZone, TOutRange<char8_t> Out, FSaveScope& Op)			{ SaveString(Out, FTextPersistence::GetTimeZone(Op.Src)); }
	static void Save(CultureName, TOutRange<char8_t> Out, FSaveScope& Op)		{ SaveString(Out, FTextPersistence::GetDateTimeCultureName(Op.Src)); }
	static void Save(CustomPattern, TOutRange<char8_t> Out, FSaveScope& Op)		{ SaveString(Out, FTextPersistence::GetCustomPattern(Op.Src)); }
	static void Load(DateTimeTicks, TIn<int64> In, FLoadScope& Op)				{ Op.State.DateTimeTicks = In; }
	static void Load(DateStyle, TIn<int8> In, FLoadScope& Op)					{ Op.State.DateStyle = In; }
	static void Load(TimeStyle, TIn<int8> In, FLoadScope& Op)					{ Op.State.TimeStyle = In; }
	static void Load(TimeZone, TInRange<char8_t> In, FLoadScope& Op)			{ Op.State.TimeZone = LoadString(In); }
	static void Load(CultureName, TInRange<char8_t> In, FLoadScope& Op)			{ Op.State.CultureName = LoadString(In); }
	static void Load(CustomPattern, TInRange<char8_t> In, FLoadScope& Op)		{ Op.State.CustomPattern = LoadString(In); }

	UE_NESS_FINISH_LOAD(FLoadScope& Op)
	{
		const FLoadState& In = Op.State;
		Op.Dst = FTextPersistence::ConstructAsDateTime(FDateTime(In.DateTimeTicks), In.DateStyle, In.TimeStyle, In.CustomPattern, In.TimeZone, In.CultureName);
	}
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextAsDateTimeSerializer);
template<> struct TTextChoice<ETextPersistenceKind::AsDateTime> : FTextAsDateTimeSerializer {};

struct FTextTransformSerializer : FTextChoiceBase
{
	static FDualStructId IndexAlternateId() { return IndexChoice("Transform"); }
	struct FLoadState { FText SourceText; uint8 TransformType = 0; };

UE_NESS_BEGIN_MEMBERS_WITH(FText, FNoState, FLoadState)
	UE_NESS_SYNTHETIC_MEMBER(SourceText, FText)
	UE_NESS_SYNTHETIC_MEMBER(TransformType, uint8)
UE_NESS_END_MEMBERS()

	static void Save(SourceText, TOut<FText> Out, FSaveScope& Op)		{ Out.SaveFull(FTextPersistence::GetTransformSourceText(Op.Src)); }
	static void Save(TransformType, TOut<uint8> Out, FSaveScope& Op)	{ Out = FTextPersistence::GetTransformType(Op.Src); }
	static void Load(SourceText, TIn<FText> In, FLoadScope& Op)			{ In.Load(Op.State.SourceText); }
	static void Load(TransformType, TIn<uint8> In, FLoadScope& Op)		{ Op.State.TransformType = In; }
	UE_NESS_FINISH_LOAD(FLoadScope& Op)									{ Op.Dst = FTextPersistence::ConstructTransform(MoveTemp(Op.State.SourceText), Op.State.TransformType); }
};
UE_NESS_BIND_NAMED_DENSE_STRUCT(FTextTransformSerializer);
template<> struct TTextChoice<ETextPersistenceKind::Transform> : FTextTransformSerializer {};

// Base of FText binding, which saves one dynamic struct whose type depends on ETextPersistenceKind
struct FTextBindingBase : ICustomBinding
{
	static ETextPersistenceKind GetKind(const FText& Src)
	{
		return FTextPersistence::GetKind(Src);
	}

	template<ETextPersistenceKind Kind>
	static FDualStructId IndexId()
	{
		return TTextChoice<Kind>::IndexAlternateId();
	}

	static bool Diff(const FText& A, const FText& B, const FBindContext&)
	{
		return DiffText(A, B);
	}
};
using FTextBinding = TChoiceBinding<FText, ETextPersistenceKind, FTextBindingBase>;
UE_NESS_BIND_NAMED_CUSTOM_STRUCT(FTextBinding);

} // namespace Ness::UE