// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessUObjectRuntime.h"
#include "VerseString.h"

struct FVerseFunction;
struct FVerseRational;
struct FReferencePropertyValue;

namespace UE
{
	struct FDynamicallyTypedValue;
}

namespace Ness::UE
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

struct FVerseRuntimeTypeIds;
struct FVerseValueWrapperIds;

// Saves a FDynamicallyTypedValue as { Type: <descriptor>, Value: <payload> } where the Type
// member is a per-kind (FRuntimeType::EKind) runtime type descriptor and the payload saves
// through the struct binding that descriptor implies: the raw payload binding for irreducible
// kinds (e.g., int, float, etc), the dynamically bound schema for script structs, the enumerator
// name for enums, and wrapper structs for array, option, tuple and map values. Null values save
// no members at all, so the descriptor is the single source of type identity.
struct FDynamicallyTypedValueBinding final : ICustomBinding
{
	using Type = ::UE::FDynamicallyTypedValue;

	FDynamicallyTypedValueBinding(const FVerseRuntimeTypeIds& InTypeIds, const FVerseValueWrapperIds& InWrapperIds)
	: TypeIds(InTypeIds)
	, WrapperIds(InWrapperIds)
	{}

	const FVerseRuntimeTypeIds& TypeIds;
	const FVerseValueWrapperIds& WrapperIds;

	virtual void	SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx) override;
	virtual void	LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override;
	virtual bool	DiffCustom(const void* A, const void* B, const FBindContext& Ctx) const override;

	// Usable without the registered binding instance, e.g. by tests.
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FVerseRationalBinding : ICustomBinding
{
	using Type = FVerseRational;
	const FMemberId MemberIds[2];

	FVerseRationalBinding(TPropertySpecifier<2>& Spec);

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

} // namespace Ness::UE

namespace Ness
{
template<> struct TCustomBind<FVerseFunction>				{ using Type = Ness::UE::FVerseFunctionBinding; };
template<> struct TCustomBind<FReferencePropertyValue>		{ using Type = Ness::UE::FReferencePropertyBinding; };
template<> struct TCustomBind<FVerseRational>				{ using Type = Ness::UE::FVerseRationalBinding; };
} // namespace Ness
