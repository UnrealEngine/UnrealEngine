// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessUObjectRuntime.h"
#include "VerseString.h"
#include "VerseRuntimeType.h"

struct FVerseFunction;
struct FVerseRational;
struct FReferencePropertyValue;

namespace UE
{
	struct FDynamicallyTypedValue;

	namespace Verse
	{
		struct FRuntimeType;
	}
}

namespace UE::Ness
{

struct FVerseFunctionBinding : ICustomBinding
{
#if WITH_VERSE_BPVM
	static constexpr uint32 NumMembers = 2;
#else // Verse VM
	static constexpr uint32 NumMembers = 1;
#endif

	using Type = FVerseFunction;
	const FMemberId MemberIds[NumMembers];

	FVerseFunctionBinding(TPropertySpecifier<NumMembers>& Spec);

	void		Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void		Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool	Diff(const Type& A, const Type& B, const FBindContext&);
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FReferencePropertyBinding : ICustomBinding
{
	using Type = FReferencePropertyValue;
	const FMemberId MemberIds[1];

	FReferencePropertyBinding(TPropertySpecifier<1>& Spec);

	void		Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void		Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool	Diff(const Type& A, const Type& B, const FBindContext&);
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FDynamicallyTypedValueBinding : ICustomBinding
{
	using Type = ::UE::FDynamicallyTypedValue;
	const FMemberId MemberIds[1];

	FDynamicallyTypedValueBinding(TPropertySpecifier<1>& Spec);

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Utility for binding leaf types for FDynamicallyTypedValues.
// Todo: Handle normalization for float/double values.
template<typename T, typename RuntimeType>
struct TDynValueLeafBinding : ICustomBinding
{
	using Type = ::UE::FDynamicallyTypedValue;
	const FMemberId MemberIds[1];

	explicit TDynValueLeafBinding(TPropertySpecifier<1>& Spec)
	: MemberIds{ GUE.Members.Value }
	{
		Spec.Members[0] = FMemberSpec(ReflectLeaf<T>, NoId);
	}

	void Save(FMemberBuilder& Dst, const Type& Src, const Type*, const FSaveContext&) const
	{
		uint64 Bits = 0;
		FMemory::Memcpy(&Bits, Src.GetDataPointer(), sizeof(T));
		Dst.AddLeaf(MemberIds[0], { ReflectLeaf<T>.Type, ReflectLeaf<T>.Width }, NoId, Bits);
	}

	void Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod) const
	{
		Dst.InitializeAsType(RuntimeType::Get());
		LoadSole<T>(Dst.GetDataPointer(), Src);
	}

	static bool Diff(const Type& A, const Type& B, const FBindContext&)
	{
		return *static_cast<const T*>(A.GetDataPointer()) != *static_cast<const T*>(B.GetDataPointer());
	}
};

using FDynValueLogicBinding  = TDynValueLeafBinding<bool, ::UE::Verse::FRuntimeTypeLogic>;
using FDynValueInt64Binding  = TDynValueLeafBinding<int64, ::UE::Verse::FRuntimeTypeInt64>;
using FDynValueFloatBinding  = TDynValueLeafBinding<double, ::UE::Verse::FRuntimeTypeFloat>;
using FDynValueChar8Binding  = TDynValueLeafBinding<verse::char8, ::UE::Verse::FRuntimeTypeChar8>;
using FDynValueChar32Binding = TDynValueLeafBinding<verse::char32, ::UE::Verse::FRuntimeTypeChar32>;

struct FDynValueNullBinding : ICustomBinding
{
	using Type = ::UE::FDynamicallyTypedValue;
	const FMemberId MemberIds[1];

	explicit FDynValueNullBinding(TPropertySpecifier<1>& Spec)
	: MemberIds{ GUE.Members.Value }
	{
		Spec.Members[0] = SpecDynamicStruct;
	}

	void Save(FMemberBuilder&, const Type&, const Type*, const FSaveContext&) const {}

	void Load(Type& Dst, FStructLoadView, ECustomLoadMethod) const { Dst.SetToNull(); }

	static bool Diff(const Type&, const Type&, const FBindContext&) { return false; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FVerseRuntimeTypeBindingScope
{
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime, FDynValueNullBinding>	Null;
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime, FDynValueLogicBinding>  Logic;
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime, FDynValueInt64Binding>  Int64;
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime, FDynValueFloatBinding>  Float;
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime, FDynValueChar8Binding>  Char8;
	TScopedStructBinding<::UE::FDynamicallyTypedValue, FDefaultRuntime, FDynValueChar32Binding> Char32;
	
	TScopedStructBinding<FVerseFunction, FDefaultRuntime, FVerseFunctionBinding> Function;

	FVerseRuntimeTypeBindingScope();
};

} // namespace UE::Ness

namespace UE::Ness
{
template<> struct TCustomBind<FVerseFunction>				{ using Type = FVerseFunctionBinding; };
template<> struct TCustomBind<FReferencePropertyValue>		{ using Type = FReferencePropertyBinding; };
template<> struct TCustomBind<::UE::FDynamicallyTypedValue> { using Type = FDynamicallyTypedValueBinding; };
} // namespace UE::Ness
