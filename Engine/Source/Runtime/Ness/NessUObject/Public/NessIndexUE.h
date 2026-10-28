// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessIndex.h"
#include "NessBindUECore.h"
#include "Concepts/UEnum.h"
#include "Concepts/UScriptStruct.h"
#include "Concepts/UObject.h"
#include "Containers/StaticArray.h"

#define UE_API NESSUOBJECT_API

struct FPropertyBagPropertyDesc;
template <typename T> struct TObjectPtr;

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
UE_API extern FGlobalIds GUEIds;

////////////////////////////////////////////////////////////////////////////////////////////////

// UE's GetOuterScope() for structs/enums named via TTypename<T>
template<class Typename>
FScopeId GetUEModule(Typename)
{
	static_assert(!sizeof(Typename), "Missing GetUEModule(TTypename<T>). "
		"All structs/enums named via explicit TTypename<T> must specify their UE module.");
	return NoId;
}

// Tag for indexing enums and structs via FUEIds
//
// Needed for non-USTRUCT/non-UENUM reused as members in multiple reflected non-USTRUCTs bound in *different* .cpp files
// Non-USTRUCT/non-UENUM bound in the same .cpp as the owning non-USTRUCT have access to the reflected binding name already.
//
// e.g.  FStructId NameStruct(TUEId<FNonUStruct>); // Put in same header as FNonUStruct
template<typename T>
struct TUEId {};

// Static UE id space
struct FUEIds
{
	template<typename T> using Tag = TUEId<T>;

	static FNameId				IndexName(FAnsiStringView Name)						{ return GUEIds.Indexer.MakeName(FName(Name)); }
	static FMemberId			IndexMember(FAnsiStringView Name)					{ return GUEIds.Indexer.NameMember(FName(Name)); }
	static FMemberId			IndexNumeral(uint16 Numeral)						{ return GUEIds.Indexer.IndexMemberNumeral(Numeral); }
	static FNumeralSequence		IndexNumerals(uint32 N)								{ return GUEIds.Indexer.IndexMemberNumerals(N); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)					{ return GUEIds.Indexer.NameType(FName(Name)); }
	static FConcreteTypenameId	IndexDecimal(uint64 Parameter)						{ return GUEIds.Indexer.IndexTypenameDecimal(Parameter); }
	static FFlatScopeId			IndexScope(FAnsiStringView Name)					{ return GUEIds.Indexer.NameScope(FName(Name)); }
	static FScopeId				IndexNested(FScopeId Outer, FAnsiStringView Name)	{ return GUEIds.Indexer.NestScope(Outer, FName(Name)); }
	static FEnumId				IndexEnum(FScopeId Scope, FAnsiStringView Name)		{ return GUEIds.Indexer.IndexEnum({Scope, GUEIds.Indexer.MakeTypename(Name)}); }
	static FStructId			IndexStruct(FScopeId Scope, FAnsiStringView Name)	{ return GUEIds.Indexer.IndexStruct({Scope, GUEIds.Indexer.MakeTypename(Name)}); }
	static FEnumId				IndexEnum(FType Type)								{ return GUEIds.Indexer.IndexEnum(Type); }
	static FStructId			IndexStruct(FType Type)								{ return GUEIds.Indexer.IndexStruct(Type); }
	UE_API static FScopeId		IndexNested(const UClass* Class);
	UE_API static FScopeId		IndexNested(const UScriptStruct* Struct);

	template<class Typename>
	static FScopeId				GetOuterScope()										{ return GetUEModule(Typename{}); }

	// No IndexNamespace() to ignore reflected namespace names and match UHT behavior 

	static FIdIndexerBase&		GetIndexer()										{ return GUEIds.Indexer; }
};

namespace Private
{
	UE_API FEnumId		IndexUEnum(const UEnum* Enum);
	UE_API FStructId	IndexUEnumAsByte(const UEnum* EnumAsStruct);
	UE_API FStructId	IndexUStruct(const UScriptStruct* Struct);
	UE_API FStructId	IndexUClass(const UClass* Class);
}

////////////////////////////////////////////////////////////////////////////////////////////////
// Todo: Profile code bloat vs indexing perf for these caches

template<::UE::CUEnum E>
FEnumId	NameEnum(TUEId<E>)
{
	static FEnumId Cache = Private::IndexUEnum(StaticEnum<E>());
	return Cache;
}

template<Enumeration E>
FStructId NameStruct(TUEId<TEnumAsByte<E>>)
{	
	static FStructId Cache = Private::IndexUEnumAsByte(StaticEnum<E>());
	return Cache;
}

template<::UE::CUScriptStruct T>
requires (requires { T::StaticStruct(); }) // Note that NoExportTypes are explicitly named below
FStructId NameStruct(TUEId<T>)
{
	static_assert(std::is_same_v<T, typename T::ThisClass>, "Non-USTRUCT inheriting from USTRUCT need unique name");
	static FStructId Cache = Private::IndexUStruct(T::StaticStruct());
	return Cache;
}

template<::UE::CUObject T>
requires (requires { T::StaticClass(); })
FStructId NameStruct(TUEId<T>)
{
	static FStructId Cache = Private::IndexUClass(T::StaticClass());
	return Cache;
}

////////////////////////////////////////////////////////////////////////////////////////////////
// Name Core types in UE id space, set /Script/CoreUObject scope and avoid literal indexing

template<typename T>
Ness::FStructId NameStruct(TUEId<TObjectPtr<T>>)
{
	static_assert(!sizeof(T), "Unsupported TObjectPtr type");
	return {};
}

inline FStructId NameStruct(TUEId<FName>)						{ return GUEIds.Structs.Name; }
inline FStructId NameStruct(TUEId<FText>)						{ return GUEIds.Structs.Text; }
inline FStructId NameStruct(TUEId<FGuid>)						{ return GUEIds.Structs.Guid; }
inline FStructId NameStruct(TUEId<TObjectPtr<UClass>>)			{ return GUEIds.Structs.ClassPtr; }
inline FStructId NameStruct(TUEId<TObjectPtr<UObject>>)			{ return GUEIds.Structs.ObjectPtr; }
inline FStructId NameStruct(TUEId<TObjectPtr<UScriptStruct>>)	{ return GUEIds.Structs.ScriptStructPtr; }
inline FStructId NameStruct(TUEId<FPropertyBagPropertyDesc>)	{ return GUEIds.Structs.PropertyBagPropertyDesc; }
inline FStructId NameStruct(TUEId<FIntPoint>)					{ return GUEIds.Structs.IntPoint; }
inline FStructId NameStruct(TUEId<FQuat>)						{ return GUEIds.Structs.Quat; }
inline FStructId NameStruct(TUEId<FTransform>)					{ return GUEIds.Structs.Transform; }
inline FStructId NameStruct(TUEId<FVector>)						{ return GUEIds.Structs.Vector; }
inline FStructId NameStruct(TUEId<FVector4>)					{ return GUEIds.Structs.Vector4; }
inline FStructId NameStruct(TUEId<FColor>)						{ return GUEIds.Structs.Color; }
inline FStructId NameStruct(TUEId<FLinearColor>)				{ return GUEIds.Structs.LinearColor; }

template<typename K, typename V>
inline TType<K, V> NameStruct(TUEId<TPair<K, V>>)				{ return { GUEIds.Scopes.CoreUObject, FTypenameId(GUEIds.Templates.Pair) }; }

template<typename K, typename V>
inline TType<K, V> NameStruct(TUEId<TMap<K, V>>)				{ return { GUEIds.Scopes.CoreUObject, FTypenameId(GUEIds.Templates.Map) }; }

template <typename T>
inline TType<T> NameStruct(TUEId<TSet<T>>)						{ return { GUEIds.Scopes.CoreUObject, FTypenameId(GUEIds.Templates.Set) }; }

} // namespace Ness::UE
namespace Ness
{
template <typename T, typename F, typename A>
inline FScopeId GetUEModule(TTypename<TSet<T, F, A>>)			{ return Ness::UE::GUEIds.Scopes.CoreUObject; }

template <typename K, typename V, typename A, typename F>
inline FScopeId GetUEModule(TTypename<TMap<K, V, A, F>>)		{ return Ness::UE::GUEIds.Scopes.CoreUObject; }
} // namespace Ness

#undef UE_API
