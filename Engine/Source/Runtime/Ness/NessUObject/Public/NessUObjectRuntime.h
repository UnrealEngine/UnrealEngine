// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBindCtti.h"
#include "NessDeclare.h"
#include "NessIndexUE.h"
#include "NessTypes.h"
#include "NessBindUECore.h"
#include "Containers/Map.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptDelegateFwd.h"

#define UE_API NESSUOBJECT_API

struct FFieldPath;

namespace Ness::UE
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
	TArray<void*>						RetiredZeroes;
	TBitArray<>							Instanced;
	TMap<FBindId, FDefaultInstance>		Instances;
	TBitArray<>							Bound;

	void								ReserveFlags(uint32 Idx);
	void								ReserveZeroes(SIZE_T Size, uint32 Alignment);
};

struct FUnsupportedStructIds
{
	void			Add(FBindId Id)					{ Ids.Add(Id); }
	bool			Contains(FBindId Id) const		{ return Ids.Contains(Id); }

private:
	TSet<FBindId>	Ids;
};

enum class EMemberFlags : uint8
{
	None						= 0,
	Transient					= 1 << 0,
	DuplicateTransient			= 1 << 1,
	NonPIEDuplicateTransient	= 1 << 2,
	NonTransactional			= 1 << 3,
	EditorOnly					= 1 << 4,
	SaveGame					= 1 << 5,
	NeverOverriden				= 1 << 6,
	AlwaysOverriden				= 1 << 7,
};
ENUM_CLASS_FLAGS(EMemberFlags);

inline EMemberFlags GetMemberFlags(const FStructDeclaration& Declaration, int32 MemberIdx)
{
	check(MemberIdx >= 0 && MemberIdx < Declaration.NumMembers);
	TConstArrayView<EMemberFlags> Flags = Declaration.GetMetadata<EMemberFlags>();
	return Flags.IsEmpty() ? EMemberFlags::None : Flags[MemberIdx];
}

struct FPropertyBindingFactories;

struct FGlobals
{
	explicit FGlobals(const FGlobalIds& Ids);
	~FGlobals();

	FEnumDeclarations			Enums;
	FSchemaBindings				Schemas;
	FCustomBindingsBottom		Customs;
	FDefaultStructs				Defaults;
	FUnsupportedStructIds		UnsupportedStructs;
	//Upgrade::FHistory			Upgrades;

	TUniquePtr<FPropertyBindingFactories>	Factories;
};
UE_API extern FGlobals GUE;

// Linked during static init of any module, i.e. possibly before GUE is constructed, see NessRegister.h
UE_API extern FStaticRegistrations GStaticRegistrations;

struct FDefaultRuntime
{
	using Ids = FIds;
	template<class T> using CustomBindings = TCustomBind<T>;

	static FEnumDeclarations&	GetEnums()			{ return GUE.Enums; }
	static FSchemaBindings&		GetSchemas()		{ return GUE.Schemas; }
	static FCustomBindings&		GetCustoms()		{ return GUE.Customs; }
	static IDefaultStructs*		GetDefaults()		{ return &GUE.Defaults; }
	static FDefaultStructs*		EditDefaults()		{ return &GUE.Defaults; }
	static FBindContext			MakeBindContext()	{ return MakeBindContext(GetCustoms()); }
	UE_API static FBindContext	MakeBindContext(const FCustomBindings& Customs);
	static FStaticRegistrations& GetStaticRegistrations() { return GStaticRegistrations; }
};

//////////////////////////////////////////////////////////////////////////

static constexpr ESizeType DefaultRangeMax = RangeSizeOf(FDefaultAllocator::SizeType{});

inline FMemberSpec DefaultRangeOf(FMemberSpec Item) { return FMemberSpec(DefaultRangeMax, Item); }

template<uint32 N>
using TPropertySpecifier = TCustomSpecifier<FIds, N>;

// Default runtime scope to declare a ctti reflected native enum
template<typename Enum, EEnumMode Mode>
using TScopedDefaultEnumDeclaration = TScopedEnumDeclaration<Enum, Mode, FDefaultRuntime>;

// Runtime scope to declare and custom bind an override for a schema bound UStruct
template<class T, class Runtime, typename CustomBinding>
struct TScopedUStructBinding : TScopedStructBinding<T, Runtime, CustomBinding>
{
	TScopedUStructBinding()
	: TScopedStructBinding<T, Runtime, CustomBinding>(GetStructId<typename Runtime::Ids, T>())
	{}
};

// Runtime scope to declare and custom bind an override for a schema bound UClass
template<class T, class Runtime, typename CustomBinding>
struct TScopedUClassBinding : TScopedStructBinding<T, Runtime, CustomBinding>
{
	TScopedUClassBinding()
	: TScopedStructBinding<T, Runtime, CustomBinding>(GetStructId<typename Runtime::Ids, T>())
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
	: MemberIds{GIds.Members.Value}
	, EnumId(GetEnumId<FIds, E>())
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
} // namespace Ness::UE
namespace Ness
{
template<Enumeration E>
struct TCustomBind<TEnumAsByte<E>> { using Type = Ness::UE::TUEnumAsByteBinding<E>; };
template<> struct TCustomBind<FFieldPath> { using Type = Ness::UE::FFieldPathBinding; };
template<> struct TCustomBind<FScriptDelegate> { using Type = Ness::UE::FDelegateBinding; };
template<> struct TCustomBind<FMulticastScriptDelegate> { using Type = Ness::UE::FMulticastInlineDelegateBinding; };

template<> struct TExternallyBound<FColor, Ness::UE::FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FGuid, Ness::UE::FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FLinearColor, Ness::UE::FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FText, Ness::UE::FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FTransform, Ness::UE::FDefaultRuntime> : std::true_type {};
template<> struct TExternallyBound<FFrameNumber, Ness::UE::FDefaultRuntime> : std::true_type {};
} // namespace Ness

#undef UE_API
