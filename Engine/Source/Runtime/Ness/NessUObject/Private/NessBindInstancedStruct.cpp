// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectRuntime.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/PropertyBag.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

FInstancedStructBinding::FInstancedStructBinding(TPropertySpecifier<2>& Spec)
	: MemberIds{ GUE.Names.NameMember("ScriptStruct"), GUE.Names.NameMember("ScriptMemory")}
{
	Spec.Members[0] = GUE.Structs.InstancedStructTypeHandle;
	Spec.Members[1] = SpecDynamicStruct;
}

void FInstancedStructBinding::Save(FMemberBuilder& Dst, const FInstancedStruct& Src, const FInstancedStruct* Default, const FSaveContext& Ctx) const
{
	const TObjectPtr<const UScriptStruct> StructRef(Src.GetScriptStruct());
	Dst.AddStruct(MemberIds[0], GUE.Structs.InstancedStructTypeHandle, SaveStruct(&StructRef, GUE.Structs.InstancedStructTypeHandle, Ctx));

	if (!StructRef)
	{
		return;
	}

	const FBindId BindId = GUE.DynamicIds.GetStruct(StructRef);
	if (Default && Default->GetScriptStruct() == StructRef)
	{
		Dst.AddStruct(MemberIds[1], BindId, SaveStructDelta(Src.GetMemory(), FBaseline(Default->GetMemory()), BindId, Ctx));
	}
	else
	{
		Dst.AddStruct(MemberIds[1], BindId, SaveStructDelta(Src.GetMemory(), FBaseline(nullptr), BindId, Ctx));
	}
}

void FInstancedStructBinding::Load(FInstancedStruct& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	FMemberLoader It(Src);

	TObjectPtr<UObject> StructRef;
	LoadStruct(&StructRef, It.GrabStruct());

	const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(StructRef);
	if (!ScriptStruct)
	{
		Dst.Reset();
		return;
	}

	if (Dst.GetScriptStruct() != ScriptStruct)
	{
		Dst.InitializeAs(ScriptStruct);
	}

	LoadStruct(Dst.GetMutableMemory(), It.GrabStruct());
}

bool FInstancedStructBinding::Diff(const FInstancedStruct& A, const FInstancedStruct& B, const FBindContext& Ctx)
{
	if (A.GetScriptStruct() != B.GetScriptStruct())
	{
		return true;
	}
	else if (!A.GetScriptStruct())
	{
		return false;
	}

	const FBindId BindId = GUE.DynamicIds.GetStruct(A.GetScriptStruct());
	return DiffStructs(A.GetMemory(), B.GetMemory(), BindId, Ctx);
}

////////////////////////////////////////////////////////////////////////////////////////////////

FInstancedStructContainerBinding::FInstancedStructContainerBinding(TPropertySpecifier<1>& Spec)
	: IItemRangeBinding(FRuntimeIds::IndexTypename(ToAnsiView(RangeBindName)))
	, MemberIds{ GUE.Members.Items }
{
	Spec.Members[0] = DefaultRangeOf(FMemberSpec(GUE.Structs.InstancedStruct));
}

void FInstancedStructContainerBinding::Save(FMemberBuilder& Dst, const FInstancedStructContainer& Src, const FInstancedStructContainer* Default, const FSaveContext& Ctx) const
{
	const FRangeBinding RangeBinding(*this, RangeSizeOf(SizeType{}));
	const FMemberBindType InnermostType(DefaultStructBindType);
	FRangeMemberBinding RangeMember = { &InnermostType, &RangeBinding, 1, FInnerId(FDeclId(GUE.Structs.InstancedStruct)), 0 };
	Dst.AddRange(MemberIds[0], { CreateRangeSchema(Ctx.Scratch, RangeMember), SaveRange(&Src, RangeMember, Ctx) });
}

void FInstancedStructContainerBinding::Load(FInstancedStructContainer& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
{
	const FRangeBinding RangeBinding(*this, RangeSizeOf(SizeType{}));
	FMemberLoader Loader(Src);
	LoadRange(&Dst, Loader.GrabRange(), MakeArrayView(&RangeBinding, 1));
}

bool FInstancedStructContainerBinding::Diff(const FInstancedStructContainer& A, const FInstancedStructContainer& B, const FBindContext& Ctx) const
{
	return DiffRanges(&A, &B, *static_cast<const IItemRangeBinding*>(this), FBindId(GUE.Structs.InstancedStruct), Ctx);
}

void FInstancedStructContainerBinding::ReadItems(FSaveRangeContext& Ctx) const
{
	const FInstancedStructContainer& Container = Ctx.Request.GetRange<FInstancedStructContainer>();
	const int32 CurrentIndex = static_cast<int32>(Ctx.Request.NumRead);

	constexpr uint64 ScratchSize = sizeof(FSaveRangeContext::Scratch);
	constexpr uint64 MaxSliceSize = ScratchSize / sizeof(FInstancedStruct);
	static_assert(MaxSliceSize > 0);
	static_assert(alignof(FInstancedStruct) <= alignof(decltype(FSaveRangeContext::Scratch)));

	FInstancedStruct* ScratchViews = reinterpret_cast<FInstancedStruct*>(Ctx.Scratch);

	if (Ctx.Request.IsFirstCall())
	{
		Ctx.Items.NumTotal = Container.Num();
		Ctx.Items.Stride = sizeof(FInstancedStruct);
	}

	const uint64 SliceSize = FMath::Min(MaxSliceSize, Ctx.Items.NumTotal - Ctx.Request.NumRead);
	for (uint64 ItemIndex = 0; ItemIndex < SliceSize; ++ItemIndex)
	{
		// Todo: Leak
		new (ScratchViews + ItemIndex) FInstancedStruct(Container[static_cast<int32>(CurrentIndex + ItemIndex)]);
	}
	Ctx.Items.Slice = { ScratchViews, SliceSize };
}

void FInstancedStructContainerBinding::MakeItems(FLoadRangeContext& Ctx) const
{
	FInstancedStructContainer& Container = Ctx.Request.GetRange<FInstancedStructContainer>();

	constexpr uint64 ScratchSize = sizeof(FLoadRangeContext::Scratch);
	constexpr uint64 MaxSliceSize = ScratchSize / sizeof(FInstancedStruct);
	static_assert(MaxSliceSize > 0);
	static_assert(alignof(FInstancedStruct) <= alignof(decltype(FLoadRangeContext::Scratch)));

	FInstancedStruct* ScratchItems = reinterpret_cast<FInstancedStruct*>(Ctx.Scratch);

	const uint64 SliceSize = FMath::Min(MaxSliceSize, Ctx.Request.NumTotal());

	if (Ctx.Request.IsFirstCall())
	{
		Container.Empty();

		if (Ctx.Request.NumTotal() == 0)
		{
			return;
		}

		for (uint64 ItemIndex = 0; ItemIndex < SliceSize; ++ItemIndex)
		{
			new (ScratchItems + ItemIndex) FInstancedStruct();
		}

		Ctx.Items.Set(ScratchItems, SliceSize);
		Ctx.Items.RequestFinalCall();
	}
	else
	{
		TArrayView<FInstancedStruct> LoadedItems = Ctx.Items.Get<FInstancedStruct>();
		Container.Append(MakeConstArrayView(LoadedItems));

		if (Ctx.Request.IsFinalCall())
		{
			for (uint64 ItemIndex = 0; ItemIndex < SliceSize; ++ItemIndex)
			{
				ScratchItems[ItemIndex].~FInstancedStruct(); //-V530 explicit destructor call, not a discarded temporary
			}
		}
		else
		{
			check(LoadedItems.Num());
			for (FInstancedStruct& Item : LoadedItems)
			{
				Item.Reset();
			}
			Ctx.Items.UpdateNum(FMath::Min(MaxSliceSize, Ctx.Request.NumMore()));
		}
	}
}

} // namespace UE::Ness
