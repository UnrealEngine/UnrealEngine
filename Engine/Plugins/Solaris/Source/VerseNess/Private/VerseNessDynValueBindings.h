// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseNessBindings.h"
#include "VerseRuntimeType.h"

namespace Ness::UE
{

// IDs for the per-kind (FRuntimeType::EKind) Verse runtime type descriptors, generated from the
// kind list. Each type kind is saved as its own named struct so the stable schema name identifies
// the kind.
struct FVerseRuntimeTypeIds
{
	explicit FVerseRuntimeTypeIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names);

#define UE_VERSENESS_COUNT_KIND(Name) + 1
	static constexpr uint32 NumKinds = 0 VERSE_ENUM_RUNTIME_TYPE_KINDS(UE_VERSENESS_COUNT_KIND);
#undef UE_VERSENESS_COUNT_KIND

	FDualStructId Kinds[NumKinds];

	// The named struct id a type kind's descriptor saves with.
	FDualStructId DescriptorId(::UE::Verse::FRuntimeType::EKind Kind) const
	{
		check(static_cast<uint32>(Kind) < NumKinds);
		return Kinds[static_cast<uint32>(Kind)];
	}
};

// IDs for the wrapper structs that composite dynamic value payloads save with, see
// FValueWrapperBinding.
struct FVerseValueWrapperIds
{
	explicit FVerseValueWrapperIds(const FCommonScopeIds& Scopes, TIdIndexer<FSensitiveName>& Names);

	FDualStructId Items;			// { Items: [<item>] } - array and map payloads
	FDualStructId MapPair;			// { Key: <payload>, Value: <payload> }
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Saves a ::UE::Verse::FRuntimeType* as one struct per type kind: the saved struct id - a stable
// schema name - identifies the kind, and the members carry the kind's parameters. Irreducible
// kinds save no members, parametric kinds (option, reference, array, map, tuple) save nested
// descriptors, and struct/enum kinds save a UScriptStruct/UEnum reference. Loading resolves
// descriptors back through the interning FRuntimeTypeX::Get() factories, which create types on
// demand, so no type needs to exist before load.
struct FRuntimeTypeKindBinding final : ICustomBinding
{
	FRuntimeTypeKindBinding(::UE::Verse::FRuntimeType::EKind InKind, const FVerseRuntimeTypeIds& InTypeIds) : Kind(InKind), TypeIds(InTypeIds) {}

	const ::UE::Verse::FRuntimeType::EKind Kind;
	const FVerseRuntimeTypeIds& TypeIds;

	virtual void SaveCustom(FMemberBuilder& Dst, const void* Src, FBaseline, const FSaveContext& Ctx) override;
	virtual void LoadCustom(void* Dst, FStructLoadView Src, ECustomLoadMethod Method) const override;
	virtual bool DiffCustom(const void* A, const void* B, const FBindContext&) const override;
};

// Composite value payloads (array elements, option values, tuple elements, map pairs) save as
// wrapper structs - the payload type at every depth is fully determined by the outermost value's
// descriptor, so wrappers carry no Type member. One stateless instance is registered under every
// wrapper id only to publish that wrapper's declaration, which FDynamicallyTypedValueBinding
// fetches back from the registry to build and walk the structs directly since raw payload memory
// carries no type info to dispatch a binding on, so no method here is ever invoked.
struct FValueWrapperBinding final : ICustomBinding
{
	virtual void SaveCustom(FMemberBuilder&, const void*, FBaseline, const FSaveContext&) override		{ unimplemented(); }
	virtual void LoadCustom(void*, FStructLoadView, ECustomLoadMethod) const override					{ unimplemented(); }
	virtual bool DiffCustom(const void*, const void*, const FBindContext&) const override				{ unimplemented(); return false; }
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FVerseRuntimeTypeBindingScope
{
	const FVerseRuntimeTypeIds& TypeIds;
	const FVerseValueWrapperIds& WrapperIds;

	// Registered under every wrapper id, see FValueWrapperBinding.
	FValueWrapperBinding WrapperBinding;

	// One binding per runtime type kind, registered at that kind's descriptor struct id.
	// Generated from the kind list so every kind gets a binding, in id order.
#define UE_VERSENESS_KIND_BINDING(Name) FRuntimeTypeKindBinding(::UE::Verse::FRuntimeType::EKind::Name, TypeIds),
	FRuntimeTypeKindBinding KindBindings[FVerseRuntimeTypeIds::NumKinds] = { VERSE_ENUM_RUNTIME_TYPE_KINDS(UE_VERSENESS_KIND_BINDING) };
#undef UE_VERSENESS_KIND_BINDING

	FDynamicallyTypedValueBinding DynamicallyTypedValueBinding{TypeIds, WrapperIds};

	FVerseRuntimeTypeBindingScope(const FVerseRuntimeTypeIds& InTypeIds, const FVerseValueWrapperIds& InWrapperIds);
	~FVerseRuntimeTypeBindingScope();
};

} // namespace Ness::UE
