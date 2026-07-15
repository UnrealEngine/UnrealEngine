// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectRuntime.h"
#include "NessBind.h"
#include "StateTreeInstanceData.h"

namespace UE::Ness::StateTree
{

struct FStateTreeInstanceDataBinding : ICustomBinding
{
	using Type = FStateTreeInstanceData;
	using Ids = FRuntimeIds;

	const FDualStructId StorageId;
	const FMemberId MemberIds[1];

	FStateTreeInstanceDataBinding(TPropertySpecifier<1>& Spec)
	: StorageId(GUE.DynamicIds.GetStruct(FStateTreeInstanceStorage::StaticStruct()))
	, MemberIds{Ids::IndexMember("Storage")}
	{
		Spec.Members[0] = StorageId;
	}

	void Save(FMemberBuilder& Dst, const FStateTreeInstanceData& Src,
	          const FStateTreeInstanceData* Default, const FSaveContext& Ctx) const
	{
		FBuiltStruct* BuiltStorage = SaveStruct(&Src.GetStorage(), StorageId, Ctx);
		Dst.AddStruct(MemberIds[0], StorageId, BuiltStorage);
	}

	void Load(FStateTreeInstanceData& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		LoadSoleStruct(&Dst.GetMutableStorage(), Src);
	}

	static bool Diff(const FStateTreeInstanceData& A, const FStateTreeInstanceData& B, const FBindContext&)
	{
		return !A.Identical(&B, 0);
	}
};

} // namespace UE::Ness::StateTree

////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Ness
{

enum class EBindMode : uint8;

void CustomBindStateTreeTypes(EBindMode Mode)
{
	new TScopedDefaultUStructBinding<FStateTreeInstanceData, StateTree::FStateTreeInstanceDataBinding>();
}

} // namespace UE::Ness

////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Ness
{
template<> struct TOccupancyOf<FStateTreeInstanceData> : FRequireAll {};
} // namespace UE::Ness
