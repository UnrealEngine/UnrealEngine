// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBindCtti.h"
#include "NessDeclare.h"
#include "NessIndex.h"
#include "NessTypes.h"
#include "NessUeCoreBindings.h"
#include "Containers/Map.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptDelegateFwd.h"

#define UE_API NESSUOBJECT_API

struct FFieldPath;
struct FPropertyBagPropertyDesc;
template <typename T> struct TObjectPtr;

namespace UE::Ness
{

struct FDefaultInstance { uint64 Ptr; };

class FDefaultStructs final : public IDefaultStructs
{
public:
	~FDefaultStructs();
	void								Bind(FBindId Id, const UScriptStruct* Struct);
	UE_API void							BindZeroes(FBindId Id, SIZE_T Size, uint32 Alignment);
	UE_API void							BindStatic(FBindId Id, const void* Struct);
	UE_API void							Drop(FBindId Id);
	virtual const void*					Find(FBindId Id) override;

	template<class T>
	void								BindZeroes(FBindId Id) { BindZeroes(Id, sizeof(T), alignof(T)); }

private:
	FMutableMemoryView					Zeroes;
	TBitArray<>							Instanced;
	TMap<FBindId, FDefaultInstance>		Instances;
	TBitArray<>							Bound;

	void								ReserveFlags(uint32 Idx);
};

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

// temporary non-intrusive mapping from UEnum->FEnumId and UStruct->FBindId,
// these ids will be owned directly by UEnum and UStruct in a future integration
struct FDynamicIds
{
	void			AddEnum(const UEnum* Enum, FEnumId Id)			{ Enums.Add(Enum, Id); }
	void			AddStruct(const UStruct* Struct, FBindId Id)
	{
		// Don't store the new id when adding a duplicated schema for a nested schema struct a in custom binding.
		// Todo: Can be cleaned up when interleaving custom binding members with schema members.
		if (!Structs.Contains(Struct))
		{
			Structs.Add(Struct, FDualStructId(Id));
		}
	}

	FEnumId			GetEnum(const UEnum* Enum) const				{ return Enums.FindChecked(Enum); }
	FDualStructId	GetStruct(const UStruct* Struct) const			{ return Structs.FindChecked(Struct); }

	FDualStructId	DropStruct(const UStruct* Struct)
	{ 
		FDualStructId Id({});
		Structs.RemoveAndCopyValue(Struct, Id);
		return Id;
	}

	FEnumId			DropEnum(const UEnum* Enum)
	{
		FEnumId Id({});
		Enums.RemoveAndCopyValue(Enum, Id);
		return Id;
	}

private:
	TMap<const UEnum*, FEnumId> Enums;
	TMap<const UStruct*, FDualStructId> Structs;
};

struct FUnsupportedStructIds
{
	void			Add(FBindId Id)					{ Ids.Add(Id); }
	bool			Contains(FBindId Id) const		{ return Ids.Contains(Id); }

private:
	TSet<FBindId>	Ids;
};

struct FMemberMetadata
{
	bool IsValid() const { return !Flags.IsEmpty(); }
	void Reset() { Flags.Empty(); }

	TArray<EPropertyFlags> Flags;
};

struct FMetadataBindings
{
	explicit FMetadataBindings(FDebugIds In) : Debug(In) {}

	void 							BindMetadata(FBindId Id, TConstArrayView<EPropertyFlags> Members);
	void							DropMetadata(FBindId Id);

	TConstArrayView<EPropertyFlags> GetMemberFlags(FBindId Id) const;

private:
	TArray<FMemberMetadata> Metadatas;
	FDebugIds				Debug;
};

struct FPropertyBindingFactories;

struct FGlobals
{
	FGlobals();
	~FGlobals();

	TIdIndexer<FSensitiveName>	Names;

	const FCommonScopeIds		Scopes;
	const FCommonEnumIds		EnumIds;
	const FCommonStructIds		Structs;
	const FCommonPropertyStructIds Properties;
	const FCommonTemplatedIds	Templates;
	const FCommonRangeIds		Ranges;
	const FCommonMemberIds		Members;
	const FVersePrimitiveIds	VersePrimitiveIds;
	const FDebugIds				Debug;

	FEnumDeclarations			Enums;
	FSchemaBindings				Schemas;
	FMetadataBindings 			Metadatas;
	FCustomBindingsBottom		Customs;
	FDefaultStructs				Defaults;
	FDynamicIds					DynamicIds;
	FUnsupportedStructIds		UnsupportedStructs;
	//Upgrade::FHistory			Upgrades;

	TUniquePtr<FPropertyBindingFactories>	Factories;
};
UE_API extern FGlobals GUE;

template<class Typename>
FScopeId GetUEModule(Typename)
{
	// todo: uncomment after introducing NameStruct(TUEId<T>) support, which will remove most of GetUEModule call sites
	//static_assert(!sizeof(Typename), "Missing GetUEModule(TTypename<T>) overload");
	return NoId;
}

struct FUEIds
{
	static FNameId				IndexName(FAnsiStringView Name)						{ return GUE.Names.MakeName(FName(Name)); }
	static FMemberId			IndexMember(FAnsiStringView Name)					{ return GUE.Names.NameMember(FName(Name)); }
	static FMemberId			IndexNumeral(uint16 Numeral)						{ return GUE.Names.IndexMemberNumeral(Numeral); }
	static FNumeralSequence		IndexNumerals(uint32 N)								{ return GUE.Names.IndexMemberNumerals(N); }
	static FConcreteTypenameId	IndexTypename(FAnsiStringView Name)					{ return GUE.Names.NameType(FName(Name)); }
	static FConcreteTypenameId	IndexDecimal(uint64 Parameter)						{ return GUE.Names.IndexTypenameDecimal(Parameter); }
	static FFlatScopeId			IndexScope(FAnsiStringView Name)					{ return GUE.Names.NameScope(FName(Name)); }
	static FEnumId				IndexEnum(FScopeId Scope, FAnsiStringView Name)		{ return GUE.Names.IndexEnum({Scope, GUE.Names.MakeTypename(Name)}); }
	static FStructId			IndexStruct(FScopeId Scope, FAnsiStringView Name)	{ return GUE.Names.IndexStruct({Scope, GUE.Names.MakeTypename(Name)}); }
	static FEnumId				IndexEnum(FType Type)								{ return GUE.Names.IndexEnum(Type); }
	static FStructId			IndexStruct(FType Type)								{ return GUE.Names.IndexStruct(Type); }
	template<class Typename>
	static FScopeId				GetOuterScope()										{ return GetUEModule(Typename{}); }
	// No IndexNamespace to ignore reflected namespace names and match UHT behavior 
	static FIdIndexerBase&		GetIndexer()										{ return GUE.Names; }
};

struct FDefaultRuntime
{
	using Ids = FUEIds;
	template<class T> using CustomBindings = TCustomBind<T>;

	static FEnumDeclarations&	GetEnums()			{ return GUE.Enums; }
	static FSchemaBindings&		GetSchemas()		{ return GUE.Schemas; }
	static FCustomBindings&		GetCustoms()		{ return GUE.Customs; }
	static IDefaultStructs*		GetDefaults()		{ return nullptr; }
};

//////////////////////////////////////////////////////////////////////////

static constexpr ESizeType DefaultRangeMax = RangeSizeOf(FDefaultAllocator::SizeType{});

inline FMemberSpec DefaultRangeOf(FMemberSpec Item) { return FMemberSpec(DefaultRangeMax, Item); }

template<uint32 N>
using TPropertySpecifier = TCustomSpecifier<FUEIds, N>;

// Default runtime scope to declare a ctti reflected native enum
template<typename Enum, EEnumMode Mode>
using TScopedDefaultEnumDeclaration = TScopedEnumDeclaration<Enum, Mode, FDefaultRuntime>;

// Runtime scope to declare and custom bind an override for a schema bound UStruct
template<class T, class Runtime, typename CustomBinding>
struct TScopedUStructBinding : TScopedStructBinding<T, Runtime, CustomBinding>
{
	TScopedUStructBinding()
	: TScopedStructBinding<T, Runtime, CustomBinding>(GUE.DynamicIds.GetStruct(T::StaticStruct()))
	{}
};

// Runtime scope to declare and custom bind an override for a schema bound UClass
template<class T, class Runtime, typename CustomBinding>
struct TScopedUClassBinding : TScopedStructBinding<T, Runtime, CustomBinding>
{
	TScopedUClassBinding()
	: TScopedStructBinding<T, Runtime, CustomBinding>(GUE.DynamicIds.GetStruct(T::StaticClass()))
	{}
};

// Default runtime scope to declare and custom bind an override for a schema bound UStruct
template<class T, typename CustomBinding>
using TScopedDefaultUStructBinding = TScopedUStructBinding<T, FDefaultRuntime, CustomBinding>;

// Default runtime scope to declare and custom bind an override for a schema bound UClass
template<class T, typename CustomBinding>
using TScopedDefaultUClassBinding = TScopedUClassBinding<T, FDefaultRuntime, CustomBinding>;

//////////////////////////////////////////////////////////////////////////

template <Enumeration E>
struct TUEnumAsByteBinding : ICustomBinding
{
	using Type = TEnumAsByte<E>;

	const FMemberId				MemberIds[1];
	const FEnumId				EnumId;

	TUEnumAsByteBinding(TPropertySpecifier<1>& Spec)
	: MemberIds{GUE.Members.Value}
	, EnumId(GetEnumId<FUEIds, E>())
	{
		static_assert(sizeof(Type) == 1);
		Spec.Members[0] = FMemberSpec(ELeafType::Enum, ELeafWidth::B8, EnumId);
	}

	void Save(FMemberBuilder& Dst, const TEnumAsByte<E>& Src, const TEnumAsByte<E>* Default, const FSaveContext& Ctx) const
	{
		Dst.AddEnum(MemberIds[0], EnumId, Src.GetIntValue());
	}
	static void Plan(FMemcpyLoadPlan& Out) { Out.Size = sizeof(Type); }
	static bool Diff(TEnumAsByte<E> A, TEnumAsByte<E> B, const FBindContext&) { return A != B; }
};

//////////////////////////////////////////////////////////////////////////
struct FFieldPathBinding : ICustomBinding
{
	using Type = FFieldPath;
	const FMemberId MemberIds[2];

	FFieldPathBinding(TPropertySpecifier<2>& Spec);

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

struct FDelegateBinding : ICustomBinding
{
	using Type = FScriptDelegate;
	const FMemberId MemberIds[2];

	FDelegateBinding(TPropertySpecifier<2>& Spec);
	
	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

struct FMulticastInlineDelegateBinding : ICustomBinding
{
	using Type = FMulticastScriptDelegate;
	const FMemberId MemberIds[1];

	FMulticastInlineDelegateBinding(TPropertySpecifier<1>& Spec);
	
	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

} // namespace UE::Ness

namespace UE::Ness
{
template<Enumeration E> requires (requires { StaticEnum<E>(); })
struct TCustomBind<TEnumAsByte<E>> { using Type = TUEnumAsByteBinding<E>; };

template<> struct TExternallyBound<FColor, FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FGuid, FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FLinearColor, FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FText, FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FTransform, FDefaultRuntime> : std::true_type {};

// Enable usage of TObjectPtr<T> as members in ctti reflected structs
template<typename T> struct	TTypename<TObjectPtr<T>>			{ static_assert(!sizeof(T), "Unsupported type for TObjectPtr"); };
template<> struct TTypename<TObjectPtr<UClass>>					{ inline static constexpr std::string_view DeclName = "ClassPtr"; };
template<> struct TTypename<TObjectPtr<UObject>>				{ inline static constexpr std::string_view DeclName = "ObjectPtr"; };
inline FScopeId GetUEModule(TTypename<TObjectPtr<UClass>>)		{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<TObjectPtr<UObject>>)		{ return GUE.Scopes.CoreUObject; }

// custom bindings
template<> struct TCustomBind<FFieldPath> { using Type = FFieldPathBinding; };
template<> struct TCustomBind<FScriptDelegate> { using Type = FDelegateBinding; };
template<> struct TCustomBind<FMulticastScriptDelegate> { using Type = FMulticastInlineDelegateBinding; };

// Tie Core types defined in NessCore to /Script/CoreUObject scope
inline FScopeId GetUEModule(TTypename<FName>)					{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FText>)					{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FIntPoint>)				{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FQuat>)					{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FTransform>)				{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FVector>)					{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FVector4>)				{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FGuid>)					{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FColor>)					{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FLinearColor>)			{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FFrameNumber>)			{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<TRange<FFrameNumber>>)	{ return GUE.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FString>)					{ return GUE.Scopes.CoreUObject; }

template<> struct TTypename<FPropertyBagPropertyDesc>			{ inline static constexpr std::string_view DeclName = "PropertyBagPropertyDesc"; };
inline FScopeId GetUEModule(TTypename<FPropertyBagPropertyDesc>){ return GUE.Scopes.CoreUObject; }

template<typename K, typename V>
inline FScopeId GetUEModule(TTypename<TPair<K,V>>)				{ return GUE.Scopes.CoreUObject; }

template <typename T, typename F, typename A>
inline FScopeId GetUEModule(TTypename<TSet<T, F, A>>)			{ return GUE.Scopes.CoreUObject; }

template <typename K, typename V, typename A, typename F>
inline FScopeId GetUEModule(TTypename<TMap<K, V, A, F>>)		{ return GUE.Scopes.CoreUObject; }

}

#undef UE_API
