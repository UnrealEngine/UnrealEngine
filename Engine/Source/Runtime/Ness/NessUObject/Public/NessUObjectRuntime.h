// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBindCtti.h"
#include "NessDeclare.h"
#include "NessIndexUE.h"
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
	explicit FGlobals(const FGlobalIds& Ids);
	~FGlobals();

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
	: MemberIds{GUEIds.Members.Value}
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
inline FScopeId GetUEModule(TTypename<TObjectPtr<UClass>>)		{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<TObjectPtr<UObject>>)		{ return GUEIds.Scopes.CoreUObject; }

// custom bindings
template<> struct TCustomBind<FFieldPath> { using Type = FFieldPathBinding; };
template<> struct TCustomBind<FScriptDelegate> { using Type = FDelegateBinding; };
template<> struct TCustomBind<FMulticastScriptDelegate> { using Type = FMulticastInlineDelegateBinding; };

// Tie Core types defined in NessCore to /Script/CoreUObject scope
inline FScopeId GetUEModule(TTypename<FName>)					{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FText>)					{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FIntPoint>)				{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FQuat>)					{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FTransform>)				{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FVector>)					{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FVector4>)				{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FGuid>)					{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FColor>)					{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FLinearColor>)			{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FFrameNumber>)			{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<TRange<FFrameNumber>>)	{ return GUEIds.Scopes.CoreUObject; }
inline FScopeId GetUEModule(TTypename<FString>)					{ return GUEIds.Scopes.CoreUObject; }

template<> struct TTypename<FPropertyBagPropertyDesc>			{ inline static constexpr std::string_view DeclName = "PropertyBagPropertyDesc"; };
inline FScopeId GetUEModule(TTypename<FPropertyBagPropertyDesc>){ return GUEIds.Scopes.CoreUObject; }

template<typename K, typename V>
inline FScopeId GetUEModule(TTypename<TPair<K,V>>)				{ return GUEIds.Scopes.CoreUObject; }

template <typename T, typename F, typename A>
inline FScopeId GetUEModule(TTypename<TSet<T, F, A>>)			{ return GUEIds.Scopes.CoreUObject; }

template <typename K, typename V, typename A, typename F>
inline FScopeId GetUEModule(TTypename<TMap<K, V, A, F>>)		{ return GUEIds.Scopes.CoreUObject; }

}

#undef UE_API
