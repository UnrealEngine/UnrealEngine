// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessIndex.h"
#include "NessBindUECore.h"
#include "Concepts/UEnum.h"
#include "Concepts/UScriptStruct.h"
#include "Concepts/UObject.h"
#include "Containers/StaticArray.h"

#define UE_API NESSUOBJECT_API

struct FFrameNumber;
struct FPropertyBagPropertyDesc;
template <typename T> struct TObjectPtr;
template <typename T> class TRange;

namespace Ness::UE
{

struct FCommonScopeIds
{
	explicit FCommonScopeIds(TIdIndexer<FSensitiveName>& Names);
	
	FScopeId					CoreUObject;
	FScopeId					Engine; // Move out?
	FScopeId					VerseNative;
};

// Common base typename of templated structs
struct FCommonTemplatedIds
{
	explicit FCommonTemplatedIds(TIdIndexer<FSensitiveName>& Names);
	
	FConcreteTypenameId			Set;
	FConcreteTypenameId			Map;
	// Distinct from Map so a CPF_ExperimentalOverridableLogic map doesn't share a type identity
	// with a plain map of the same Key/Value types.
	FConcreteTypenameId			OverridableMap;
	FConcreteTypenameId			OverridableArray;
	FConcreteTypenameId			Pair;
};

// Common range bind names
struct FCommonRangeIds
{
	explicit FCommonRangeIds(TIdIndexer<FSensitiveName>& Names);
	
	FConcreteTypenameId			Set;
	FConcreteTypenameId			Map;
	FConcreteTypenameId			LeafArray;
	FConcreteTypenameId			TrivialArray;
	FConcreteTypenameId			NonTrivialArray;
	FConcreteTypenameId			StaticArray;
	FConcreteTypenameId			TrivialOptional;
	FConcreteTypenameId			IntrusiveOptional;
	FConcreteTypenameId			NonIntrusiveOptional;
	FConcreteTypenameId			String;
	FConcreteTypenameId			Utf8String;
	FConcreteTypenameId			AnsiString;
	FConcreteTypenameId			VerseString;
};

struct FCommonEnumIds
{
	explicit FCommonEnumIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names);
	
	FEnumId						PixelFormat;
};

struct FCommonPropertyStructIds
{
	explicit FCommonPropertyStructIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names);

	FDualStructId				Property;
	FDualStructId				Int8Property;
	FDualStructId				ByteProperty;
	FDualStructId				IntProperty;
	FDualStructId				FloatProperty;
	FDualStructId				UInt64Property;
	FDualStructId				ClassProperty;
	FDualStructId				UInt32Property;
	FDualStructId				InterfaceProperty;
	FDualStructId				NameProperty;
	FDualStructId				StrProperty;
	FDualStructId				ObjectProperty;
	FDualStructId				BoolProperty;
	FDualStructId				UInt16Property;
	FDualStructId				StructProperty;
	FDualStructId				ArrayProperty;
	FDualStructId				Int64Property;
	FDualStructId				DelegateProperty;
	FDualStructId				NumericProperty;
	FDualStructId				MulticastDelegateProperty;
	FDualStructId				ObjectPropertyBase;
	FDualStructId				WeakObjectProperty;
	FDualStructId				LazyObjectProperty;
	FDualStructId				SoftObjectProperty;
	FDualStructId				TextProperty;
	FDualStructId				Int16Property;
	FDualStructId				DoubleProperty;
	FDualStructId				SoftClassProperty;
	FDualStructId				MapProperty;
	FDualStructId				SetProperty;
	FDualStructId				EnumProperty;
	FDualStructId				MulticastInlineDelegateProperty;
	FDualStructId				MulticastSparseDelegateProperty;
	FDualStructId				FieldPathProperty;
	FDualStructId				OptionalProperty;
	FDualStructId				Utf8StrProperty;
	FDualStructId				AnsiStrProperty;
	FDualStructId				VerseStringProperty;
	// Name based Verse BPVM property classes declared with CASTCLASS_None
	FDualStructId				VerseFunctionProperty;
	FDualStructId				VerseDynamicProperty;
	FDualStructId				VerseClassProperty;
	FDualStructId				ReferenceProperty;

	TStaticArray<FOptionalStructId, 64> PrimitiveIds;
};

struct FCommonStructIds
{
	explicit FCommonStructIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names);
	
	FDualStructId				Name;
	FDualStructId				Text;
	FDualStructId				Guid;
	FDualStructId				FieldPath;
	FDualStructId				Struct;
	FDualStructId				Class;
	FDualStructId				ClassDefaultInstance;
	FDualStructId				Function;
	FDualStructId				ScriptStruct;
	FDualStructId				UserDefinedStruct;
	FDualStructId				UserDefinedStructDefaultInstance;
	FDualStructId				Enum;
	FDualStructId				SoftObjectPath;
	FDualStructId				ClassPtr;
	FDualStructId				ObjectPtr;
	FDualStructId				ScriptStructPtr;
	FDualStructId				WeakObjectPtr;
	FDualStructId				LazyObjectPtr;
	FDualStructId				SoftObjectPtr;
	FDualStructId				ScriptInterface;
	FDualStructId				Delegate;
	FDeclId						MulticastDelegate;
	FBindId						MulticastInlineDelegate;
	FDualStructId				MulticastSparseDelegate;
	FDualStructId				PropertyBag;
	FDualStructId				PropertyBagContainerTypes;
	FDualStructId				PropertyBagMeta;
	FDualStructId				PropertyBagPropertyDesc;
	FDualStructId				InstancedStruct;
	FDualStructId				InstancedStructContainer;
	FDualStructId				InstancedStructContainerItem;
	FDualStructId				InstancedPropertyBag;
	FDualStructId				IntPoint;
	FDualStructId				Quat;
	FDualStructId				Transform;
	FDualStructId				Vector;
	FDualStructId				Vector4;
	FDualStructId				Color;
	FDualStructId				LinearColor;
};

struct FCommonMemberIds
{
	explicit FCommonMemberIds(TIdIndexer<FSensitiveName>& Names);
	
	FMemberId					Key;
	FMemberId					Value;
	FMemberId					Assign;
	FMemberId					Remove;
	FMemberId					Insert;
	FMemberId					Modify;
	FMemberId					Id;
	FMemberId					Object;
	FMemberId					PropertyBag;
	FMemberId					Function;
	FMemberId					Invocations;
	FMemberId					Path;
	FMemberId					Owner;
	FMemberId					Items;
	FMemberId					Numerator;
	FMemberId					Denominator;
	FMemberId					Type;
	FMemberId					Params;
};

struct FVersePrimitiveIds
{
	explicit FVersePrimitiveIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names);

	FDualStructId Dynamic;					// FDynamicallyTypedValue
	FDualStructId Logic;					// bool
	FDualStructId Float;					// double
	FDualStructId Char8;					// verse::char8
	FDualStructId Char32;					// verse::char32
	FDualStructId Int64;					// int64
	FDualStructId Rational;					// FVerseRational
	FDualStructId String;					// verse::string
	FDualStructId Function;					// FVerseFunction
	FDualStructId ReferencePropertyValue;	// FReferencePropertyValue
};

struct FGlobalIds
{
	UE_API FGlobalIds();
	UE_API ~FGlobalIds();

	TIdIndexer<FSensitiveName>	Indexer;

	const FCommonScopeIds		Scopes;
	const FCommonEnumIds		EnumIds;
	const FCommonStructIds		Structs;
	const FCommonPropertyStructIds Properties;
	const FCommonTemplatedIds	Templates;
	const FCommonRangeIds		Ranges;
	const FCommonMemberIds		Members;
	const FVersePrimitiveIds	VersePrimitiveIds;
	const FDebugIds				Debug;
};
UE_API extern FGlobalIds GIds;

////////////////////////////////////////////////////////////////////////////////////////////////

// UE's GetOuterScope() for structs/enums named via TTypename<T>
template<class Typename>
FScopeId GetUEModule(Typename)
{
	static_assert(!sizeof(Typename), "Missing GetUEModule(TTypename<T>). "
		"All structs/enums named via explicit TTypename<T> must specify their UE module.");
	return NoId;
}

// Tag for indexing enums and structs via FIds
//
// Needed for non-USTRUCT/non-UENUM reused as members in multiple reflected non-USTRUCTs bound in *different* .cpp files
// Non-USTRUCT/non-UENUM bound in the same .cpp as the owning non-USTRUCT have access to the reflected binding name already.
//
// e.g.  FStructId NameStruct(TId<FNonUStruct>); // Put in same header as FNonUStruct
template<typename T>
struct TId {};

// Static UE id space
struct FIds
{
	template<typename T> using Tag = TId<T>;

	static FNameId				IndexName(FAnsiStringView Name)						{ return GIds.Indexer.MakeName(FName(Name)); }
	static FMemberId			IndexMember(FAnsiStringView Name)					{ return GIds.Indexer.NameMember(FName(Name)); }
	static FMemberId			IndexNumeral(uint16 Numeral)						{ return GIds.Indexer.IndexMemberNumeral(Numeral); }
	static FNumeralSequence		IndexNumerals(uint32 N)								{ return GIds.Indexer.IndexMemberNumerals(N); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)					{ return GIds.Indexer.NameType(FName(Name)); }
	static FConcreteTypenameId	IndexDecimal(uint64 Parameter)						{ return GIds.Indexer.IndexTypenameDecimal(Parameter); }
	static FFlatScopeId			IndexScope(FAnsiStringView Name)					{ return GIds.Indexer.NameScope(FName(Name)); }
	static FScopeId				IndexNested(FScopeId Outer, FAnsiStringView Name)	{ return GIds.Indexer.NestScope(Outer, FName(Name)); }
	static FEnumId				IndexEnum(FScopeId Scope, FAnsiStringView Name)		{ return GIds.Indexer.IndexEnum({Scope, GIds.Indexer.MakeTypename(Name)}); }
	static FStructId			IndexStruct(FScopeId Scope, FAnsiStringView Name)	{ return GIds.Indexer.IndexStruct({Scope, GIds.Indexer.MakeTypename(Name)}); }
	static FEnumId				IndexEnum(FType Type)								{ return GIds.Indexer.IndexEnum(Type); }
	static FStructId			IndexStruct(FType Type)								{ return GIds.Indexer.IndexStruct(Type); }
	UE_API static FScopeId		IndexNested(const UClass* Class);
	UE_API static FScopeId		IndexNested(const UScriptStruct* Struct);

	template<class Typename>
	static FScopeId				GetOuterScope()										{ return GetUEModule(Typename{}); }

	// No IndexNamespace() to ignore reflected namespace names and match UHT behavior 

	static FIdIndexerBase&		GetIndexer()										{ return GIds.Indexer; }
};

UE_API FType			IndexNestedType(FType Outer, FAnsiStringView Name);
UE_API FType			IndexNestedType(FStructId Outer, FAnsiStringView Name);

namespace Private
{
	UE_API FEnumId		IndexUEnum(const UEnum* Enum);
	UE_API FStructId	IndexUStruct(const UScriptStruct* Struct);
	UE_API FStructId	IndexUClass(const UClass* Class);
}

////////////////////////////////////////////////////////////////////////////////////////////////
// Todo: Profile code bloat vs indexing perf for these caches

template<::UE::CUEnum E>
FEnumId	NameEnum(TId<E>)
{
	static FEnumId Cache = Private::IndexUEnum(StaticEnum<E>());
	return Cache;
}

template<::UE::CUScriptStruct T>
requires (requires { T::StaticStruct(); }) // Note that NoExportTypes are explicitly named below
FStructId NameStruct(TId<T>)
{
	static_assert(std::is_same_v<T, typename T::ThisClass>, "Non-USTRUCT inheriting from USTRUCT need unique name");
	static FStructId Cache = Private::IndexUStruct(T::StaticStruct());
	return Cache;
}

template<::UE::CUObject T>
requires (requires { T::StaticClass(); })
FStructId NameStruct(TId<T>)
{
	static FStructId Cache = Private::IndexUClass(T::StaticClass());
	return Cache;
}

////////////////////////////////////////////////////////////////////////////////////////////////
// Name Core types in UE id space, set /Script/CoreUObject scope and avoid literal indexing

template<typename T>
Ness::FStructId NameStruct(TId<TObjectPtr<T>>)
{
	static_assert(!sizeof(T), "Unsupported TObjectPtr type");
	return {};
}

inline FStructId NameStruct(TId<FName>)						{ return GIds.Structs.Name; }
inline FStructId NameStruct(TId<FText>)						{ return GIds.Structs.Text; }
inline FStructId NameStruct(TId<FGuid>)						{ return GIds.Structs.Guid; }
inline FStructId NameStruct(TId<TObjectPtr<UClass>>)		{ return GIds.Structs.ClassPtr; }
inline FStructId NameStruct(TId<TObjectPtr<UObject>>)		{ return GIds.Structs.ObjectPtr; }
inline FStructId NameStruct(TId<TObjectPtr<UScriptStruct>>)	{ return GIds.Structs.ScriptStructPtr; }
inline FStructId NameStruct(TId<FPropertyBagPropertyDesc>)	{ return GIds.Structs.PropertyBagPropertyDesc; }
inline FStructId NameStruct(TId<FIntPoint>)					{ return GIds.Structs.IntPoint; }
inline FStructId NameStruct(TId<FQuat>)						{ return GIds.Structs.Quat; }
inline FStructId NameStruct(TId<FTransform>)				{ return GIds.Structs.Transform; }
inline FStructId NameStruct(TId<FVector>)					{ return GIds.Structs.Vector; }
inline FStructId NameStruct(TId<FVector4>)					{ return GIds.Structs.Vector4; }
inline FStructId NameStruct(TId<FColor>)					{ return GIds.Structs.Color; }
inline FStructId NameStruct(TId<FLinearColor>)				{ return GIds.Structs.LinearColor; }

template<typename K, typename V>
inline TType<K, V> NameStruct(TId<TPair<K, V>>)				{ return { GIds.Scopes.CoreUObject, FTypenameId(GIds.Templates.Pair) }; }

template<typename K, typename V>
inline TType<K, V> NameStruct(TId<TMap<K, V>>)				{ return { GIds.Scopes.CoreUObject, FTypenameId(GIds.Templates.Map) }; }

template <typename T>
inline TType<T> NameStruct(TId<TSet<T>>)					{ return { GIds.Scopes.CoreUObject, FTypenameId(GIds.Templates.Set) }; }

} // namespace Ness::UE
namespace Ness
{
template <typename T, typename F, typename A>
inline FScopeId GetUEModule(TTypename<TSet<T, F, A>>)		{ return Ness::UE::GIds.Scopes.CoreUObject; }

template <typename K, typename V, typename A, typename F>
inline FScopeId GetUEModule(TTypename<TMap<K, V, A, F>>)	{ return Ness::UE::GIds.Scopes.CoreUObject; }

template <typename T>
inline FScopeId GetUEModule(TTypename<TRange<T>>)			{ return Ness::UE::GIds.Scopes.CoreUObject; }

inline FScopeId GetUEModule(TTypename<FFrameNumber>)		{ return Ness::UE::GIds.Scopes.CoreUObject; }

// UHT only allows unscoped UENUMs as TEnumAsByte<E> UPROPERTY members, which are always saved as 8-bit enums.
// Reject reflecting such an enum E as a leaf of its own size so that no UENUM is saved at two widths.
// This covers natively bound members and container items as well as hand-written bindings
// that specify, add or grab leaves as E, e.g. Specify<E>(Id), AddEnum(Name, Id, E) and GrabLeaf().As<E>().
// Hand-written bindings that spell out another leaf type or width aren't checked statically,
// but the runtime asserts when binding or saving if the same enum is bound at different widths.
//
// UE::CUEnum detects StaticEnum<E>, which UHT declares in the .generated.h that the header defining E includes.
// Enums only mirrored to UHT under !CPP, e.g. in NoExportTypes.h, are detected only where that .generated.h is included.
template<class T>
concept WideUnscopedUEnum = ::UE::CUEnum<T> && std::is_convertible_v<T, int> && sizeof(T) > 1;

namespace Private
{
	template<class T>
	consteval FUnpackedLeafType RejectWideUnscopedUEnum()
	{
		static_assert(!WideUnscopedUEnum<T>, "Bind wide unscoped UENUMs as TEnumAsByte<E> or convert them to enum class");
		return { ELeafType::Enum, LeafWidth<sizeof(T)> };
	}
}

template<Enumeration T> requires WideUnscopedUEnum<T>
inline constexpr FUnpackedLeafType ReflectEnum<T> = Private::RejectWideUnscopedUEnum<T>();
} // namespace Ness

template<typename T>
using TUEId = Ness::UE::TId<T>;

#undef UE_API
