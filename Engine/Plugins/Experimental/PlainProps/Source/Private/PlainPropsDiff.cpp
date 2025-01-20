// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsDiff.h"
#include "PlainPropsBind.h"
#include "PlainPropsInternalBind.h"
#include "PlainPropsInternalDiff.h"

namespace PlainProps
{

static bool DiffItem(const void* A, const void* B, FDiffContext& Ctx, FRangeMemberBinding Range);
static bool DiffItem(const void* A, const void* B, FDiffContext& Ctx, FStructSchemaId Struct);

static bool DiffMember(FLeafMemberBinding Member, const void* OwnerA, const void* OwnerB, FDiffContext& Ctx, FOptionalMemberId Name)
{
	const uint8* A = At(OwnerA, Member.Offset);
	const uint8* B = At(OwnerB, Member.Offset);
	if (DiffLeaf(A, B, Member.Leaf))
	{
		Ctx.Out.Add({Member.Leaf.Pack(), Name, {Member.Enum}, A, B});
		return true;
	}
	return false;
}

static bool DiffMember(FRangeMemberBinding Member, const void* OwnerA, const void* OwnerB, FDiffContext& Ctx, FOptionalMemberId Name)
{
	FRangeBinding Binding = Member.RangeBindings[0];
	FMemberBindType InnerType = Member.InnerTypes[0];
	EMemberKind InnerKind = InnerType.GetKind();
	const uint8* A = At(OwnerA, Member.Offset);
	const uint8* B = At(OwnerB, Member.Offset);

	bool bDiff;
	if (Binding.IsLeafBinding())
	{
		bDiff = Binding.AsLeafBinding().DiffLeaves(A, B);
	}
	else
	{
		const IItemRangeBinding& ItemBinding = Binding.AsItemBinding();
		if (InnerKind == EMemberKind::Struct)
		{
			bDiff = DiffItemRange(A, B, ItemBinding, Ctx, static_cast<FStructSchemaId>(Member.InnermostSchema.Get()));
		}
		else if (InnerKind == EMemberKind::Leaf)
		{
			bDiff = DiffItemRange(A, B, ItemBinding, Ctx, SizeOf(GetItemWidth(InnerType.AsLeaf())));
		}
		else
		{
			bDiff = DiffItemRange(A, B, ItemBinding, Ctx, GetInnerRange(Member));
		}
	}
	if (bDiff)
	{
		Ctx.Out.Add({FMemberBindType(Binding.GetSizeType()), Name, {.Range = Binding}, A, B});
	}
	return bDiff;
}

static bool DiffMembers(FStructSchemaId BindId, const void* A, const void* B, FDiffContext& Ctx);

inline bool DiffStruct(FStructSchemaId BindId, const void* A, const void* B, FDiffContext& Ctx)
{
	if (const ICustomBinding* Custom = Ctx.Customs.FindStruct(BindId))
	{
		return Custom->DiffCustom(A, B);
	}
	return DiffMembers(BindId, A, B, Ctx);
}

static bool DiffMember(FStructMemberBinding Member, const void* OwnerA, const void* OwnerB, FDiffContext& Ctx, FMemberId Name)
{
	const uint8* A = At(OwnerA, Member.Offset);
	const uint8* B = At(OwnerB, Member.Offset);
	if (DiffStruct(Member.Id, A, B, Ctx))
	{
		Ctx.Out.Add({FMemberBindType(Member.Type), Name, {.Struct = Member.Id}, A, B});
		return true;
	}
	return false;
}

static bool DiffMember(/* in-out */ FMemberVisitor& It, const void* A, const void* B, FDiffContext& Ctx, FMemberId Name)
{
	switch (It.PeekKind())
	{
	case EMemberKind::Leaf:		return DiffMember(It.GrabLeaf(), A, B, Ctx, Name);
	case EMemberKind::Range:	return DiffMember(It.GrabRange(), A, B, Ctx, Name);
	case EMemberKind::Struct:	return DiffMember(It.GrabStruct(), A, B, Ctx, Name);
	}
	return true;
}


static bool DiffMembers(FStructSchemaId BindId, const void* A, const void* B, FDiffContext& Ctx)
{
	const FSchemaBinding& Schema = Ctx.Schemas.GetStruct(BindId);
	const FStructDeclaration& Declaration = Ctx.Types.Get(Schema.DeclId);
	
	FMemberVisitor It(Schema);
	if (Schema.HasSuper())
	{
		if (DiffMembers(It.GrabSuper(), A, B, Ctx))
		{
			return true;
		}
	}

	for (FMemberId Name : Declaration.GetMemberOrder())
	{
		if (DiffMember(/* in-out */It, A, B, Ctx, Name))
		{
			return true;
		}
	}

	check(!It.HasMore());
	return false;
}

static bool DiffItem(const void* A, const void* B, FDiffContext& Ctx, FRangeMemberBinding Range)
{
	return DiffMember(Range, A, B, Ctx, NoId);
}

static bool DiffItem(const void* A, const void* B, FDiffContext& Ctx, FStructSchemaId Id)
{
	return DiffStruct(Id, A, B, Ctx);
}

////////////////////////////////////////////////////////////////////////////////////////////////

bool DiffStructs(FStructSchemaId BindId, const void* A, const void* B, FDiffContext& Ctx)
{
	if (const ICustomBinding* Custom = Ctx.Customs.FindStruct(BindId))
	{
		// Currently no way for DiffCustom to emit deeper diff into
		return Custom->DiffCustom(A, B);
	}
	return DiffMembers(BindId, A, B, Ctx);
}

} // namespace PlainProps