// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBindTraits.h"
#include "NessUObjectMetaBindingsInternal.h"
#include "NessUObjectRuntime.h"
#include "Templates/PimplPtr.h"

class FText;
enum class ETextPersistenceKind : uint8;

namespace Ness::UE
{
class FTextKindIds;

// Base for FTextBinding and per-kind bindings
struct FTextBindingBase : ICustomBinding
{
	static bool Diff(const FText& A, const FText& B, const FBindContext&);
	static FDualStructId KindToStruct(ETextPersistenceKind Kind);
};

// Saves one dynamic struct member and dispatches to per-kind binding
struct FTextBinding : FTextBindingBase
{
	UE_CUSTOM_BIND_MEMBERS(FText, Payload);
	const FTextKindIds&	KindIds;

	FTextBinding(TPropertySpecifier<NumMembers>& Spec);

	void Save(FMemberBuilder& Dst, const FText& Src, const FText* Default, const FSaveContext& Ctx) const;
	void Load(FText& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
};
} // namespace Ness::UE
namespace Ness
{
template<> struct TCustomBind<FText> { using Type = Ness::UE::FTextBinding; };
template<> struct TOccupancyOf<FText> : FRequireAll {};
} // namespace Ness
namespace Ness::UE
{

// Binds FText and internal types
[[nodiscard]] TPimplPtr<struct FTextBindings> BindTextTypes();

} // namespace Ness::UE
