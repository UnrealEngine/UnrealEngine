// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessIndex.h"
#include "NessUeCoreBindings.h"
#include "Containers/StaticArray.h"

#define UE_API NESSUOBJECT_API

namespace UE::Ness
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
	FDualStructId				InstancedStructTypeHandle;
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

template<class Typename>
FScopeId GetUEModule(Typename)
{
	// todo: uncomment after introducing NameStruct(TUEId<T>) support, which will remove most of GetUEModule call sites
	//static_assert(!sizeof(Typename), "Missing GetUEModule(TTypename<T>) overload");
	return NoId;
}

struct FUEIds
{
	static FNameId				IndexName(FAnsiStringView Name)						{ return GUEIds.Indexer.MakeName(FName(Name)); }
	static FMemberId			IndexMember(FAnsiStringView Name)					{ return GUEIds.Indexer.NameMember(FName(Name)); }
	static FMemberId			IndexNumeral(uint16 Numeral)						{ return GUEIds.Indexer.IndexMemberNumeral(Numeral); }
	static FNumeralSequence		IndexNumerals(uint32 N)								{ return GUEIds.Indexer.IndexMemberNumerals(N); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)					{ return GUEIds.Indexer.NameType(FName(Name)); }
	static FConcreteTypenameId	IndexDecimal(uint64 Parameter)						{ return GUEIds.Indexer.IndexTypenameDecimal(Parameter); }
	static FFlatScopeId			IndexScope(FAnsiStringView Name)					{ return GUEIds.Indexer.NameScope(FName(Name)); }
	static FEnumId				IndexEnum(FScopeId Scope, FAnsiStringView Name)		{ return GUEIds.Indexer.IndexEnum({Scope, GUEIds.Indexer.MakeTypename(Name)}); }
	static FStructId			IndexStruct(FScopeId Scope, FAnsiStringView Name)	{ return GUEIds.Indexer.IndexStruct({Scope, GUEIds.Indexer.MakeTypename(Name)}); }
	static FEnumId				IndexEnum(FType Type)								{ return GUEIds.Indexer.IndexEnum(Type); }
	static FStructId			IndexStruct(FType Type)								{ return GUEIds.Indexer.IndexStruct(Type); }
	template<class Typename>
	static FScopeId				GetOuterScope()										{ return GetUEModule(Typename{}); }
	// No IndexNamespace to ignore reflected namespace names and match UHT behavior 
	static FIdIndexerBase&		GetIndexer()										{ return GUEIds.Indexer; }
};

} // namespace UE::Ness

#undef UE_API
