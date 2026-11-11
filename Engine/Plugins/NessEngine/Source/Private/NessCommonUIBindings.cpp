// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessEngineBindings.h"
#include "NessUObjectMacrosInternal.h"
#include "NessUObjectRuntime.h"
#include "NessUObjectBindingsInternal.h" // BindStruct()
#include "NessRoundtripTest.h" // EBindMode
#include "NessBind.h"
#include "NessLoad.h"
#include "NessSave.h"
#include "CommonTextBlock.h"

namespace Ness::UE
{
inline FDualStructId IndexSchemaCommonTextBlock() { return FDualStructId(FIds::IndexStruct(FIds::IndexNested(UCommonTextBlock::StaticClass()), "Schema")); }
}

namespace Ness::UE::CommonUI
{

////////////////////////////////////////////////////////////////////////////////////////////////

// Custom bind UCommonTextBlock to replicate UCommonTextBlock::Serialize to save some 
// style properties as defaults when a text style is set (these are members of the super classes).
struct UCommonTextBlockBinding : ICustomBinding
{
	UE_CUSTOM_BIND_MEMBERS(UCommonTextBlock, Schema);

	const FDualStructId SchemaId;

	UCommonTextBlockBinding(TPropertySpecifier<NumMembers>& Spec)
	: SchemaId(IndexSchemaCommonTextBlock())
	{
		Spec.Members[M::Schema] = FDeclId(SchemaId);
	}

	void Save(FMemberBuilder& Dst, const UCommonTextBlock& Src, const UCommonTextBlock* Default, const FSaveContext& Ctx) const
	{
#if WITH_EDITORONLY_DATA
		// Todo: Don't const_cast and mutate Src.
		// Can subset bindings in a local save context be an alternative to filter which super members to save?
		::UE::CommonUI::Private::FScopedResetStyleDerivedProperties ResetStyleDerivedProperties(const_cast<UCommonTextBlock&>(Src));
#endif
		Dst.AddStruct(MemberIds[M::Schema], FBindId(SchemaId), SaveStructDelta(&Src, FBaseline(Default), FBindId(SchemaId), Ctx));
	}

	void Load(UCommonTextBlock& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		LoadSoleStruct(&Dst, Src);
	}

	// Delegate to the nested schema so roundtrip diffs report the actual member paths
	template<class ContextType>
	bool Diff(const UCommonTextBlock& A, const UCommonTextBlock& B, ContextType& Ctx) const
	{
		return DiffStructs(&A, &B, FBindId(SchemaId), Ctx);
	}
};

} // namespace Ness::UE::CommonUI

////////////////////////////////////////////////////////////////////////////////////////////////

namespace Ness::UE
{
void CustomBindCommonUITypes(EBindMode Mode)
{
	// Todo: Ownership / memory leak
	// temp: create a custom UCommonTextBlock binding with a nested /Script/CommonUI.CommonTextBlock.Schema reflected property binding
	BindStruct(FBindId(IndexSchemaCommonTextBlock()), UCommonTextBlock::StaticClass());
	new TScopedDefaultUClassBinding<UCommonTextBlock, CommonUI::UCommonTextBlockBinding>();
}
} // namespace Ness::UE
