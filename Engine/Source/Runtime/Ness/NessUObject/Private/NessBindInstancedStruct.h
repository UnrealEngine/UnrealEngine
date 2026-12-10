// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessUObjectRuntime.h"
#include "UObject/ObjectPtr.h"

class UScriptStruct;
struct FInstancedStruct;
struct FInstancedStructContainer;

namespace Ness::UE
{

struct FInstancedStructBinding : ICustomBinding
{
	using Type = FInstancedStruct;
	const FMemberId MemberIds[2];

	FInstancedStructBinding(TPropertySpecifier<2>& Spec);

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext&) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext&);
};

struct FInstancedStructContainerBinding : ICustomBinding, IItemRangeBinding
{
	using Type = FInstancedStructContainer;
	// Item types are saved as a range of ScriptStructPtr
	using FItemTypes = TArray<TObjectPtr<const UScriptStruct>>;

	const FMemberId						MemberIds[2];
	const TMemberSerializer<FItemTypes>	TypeSerializer;

	using SizeType = int32;
	inline static constexpr std::string_view RangeBindName = "InstancedStructContainer";

	FInstancedStructContainerBinding(TPropertySpecifier<2>& Spec);

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext& Ctx) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	bool			Diff(const Type& A, const Type& B, const FBindContext& Ctx) const;

	virtual void	ReadItems(FSaveRangeContext& Ctx) const override;
	virtual void	MakeItems(FLoadRangeContext& Ctx) const override;
};

struct FInstancedStructContainerItem
{
	const UScriptStruct*	ScriptStruct;
	uint8*					Memory;
};

struct FInstancedStructContainerItemBinding : ICustomBinding
{
	using Type = FInstancedStructContainerItem;
	const FMemberId MemberIds[1];

	FInstancedStructContainerItemBinding(TPropertySpecifier<1>& Spec);

	void			Save(FMemberBuilder& Dst, const Type& Src, const Type* Default, const FSaveContext& Ctx) const;
	void			Load(Type& Dst, FStructLoadView Src, ECustomLoadMethod Method) const;
	static bool		Diff(const Type& A, const Type& B, const FBindContext& Ctx);
};

} // namespace Ness::UE
namespace Ness
{
template<> struct TCustomBind<FInstancedStruct> { using Type = Ness::UE::FInstancedStructBinding; };
template<> struct TCustomBind<FInstancedStructContainer> { using Type = Ness::UE::FInstancedStructContainerBinding; };
template<> struct TTypename<Ness::UE::FInstancedStructContainerItem> { inline static constexpr std::string_view DeclName = "InstancedStructContainerItem"; };
} // namespace Ness
