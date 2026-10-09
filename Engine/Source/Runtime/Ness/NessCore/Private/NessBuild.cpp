// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBuild.h"
#include "NessIndex.h"
#include "NessInternalBuild.h"
#include "NessInternalFormat.h"
#include "NessVisitDeclaration.h"
#include "Serialization/VarInt.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Hash/xxhash.h"

namespace UE::Ness
{

uint8* FScratchAllocator::AllocateInNewPage(SIZE_T Size, uint32 Alignment)
{
	const uint32 Padding = Alignment > MIN_ALIGNMENT ? Alignment - MIN_ALIGNMENT : 0u;

	if (Size + Padding >= DataSize || (DataSize - Size - Padding) < static_cast<uint32>(PageEnd - Cursor))
	{
		SIZE_T LonePageSize = offsetof(FPage, Data) + Size + Padding;

		FPage*& PrevPage = LastPage ? LastPage->PrevPage : LastPage;
		FPage Header = { PrevPage };
		PrevPage = new (FMemory::Malloc(LonePageSize)) FPage { Header };
		return Align(PrevPage->Data, Alignment);
	}
	
	FPage Header = { LastPage };
	LastPage = new (FMemory::Malloc(PageSize)) FPage { Header };
	uint8* Out = Align(LastPage->Data, Alignment);
	Cursor = Out + Size;
	PageEnd = LastPage->Data + DataSize;
	check(Cursor <= PageEnd);
	return Out;
}

void FScratchAllocator::Reset()
{
	for (FPage* It = LastPage; It; )
	{
		FPage* Prev = It->PrevPage;
		FMemory::Free(It);
		It = Prev;
	}

	Cursor = nullptr;
	PageEnd = nullptr;
	LastPage = nullptr;
}

FMemberType& FMemberDeclaration::EditInnermostType(FScratchAllocator& Scratch)
{
	if (NumInnerRanges > 1)
	{
		FMemberType* Clone = Scratch.AllocateArray<FMemberType>(NumInnerRanges);
		FMemory::Memcpy(Clone, NestedRangeTypes, NumInnerRanges * sizeof(FMemberType));
		NestedRangeTypes = Clone;
		return Clone[NumInnerRanges - 1];
	}

	return NumInnerRanges == 0 ? Type : InnerRangeType;
}

//////////////////////////////////////////////////////////////////////////

FBuiltRange* FBuiltRange::Create(FScratchAllocator& Scratch, uint64 NumItems, SIZE_T ItemSize)
{
	check(NumItems > 0);
	FBuiltRange* Out = new (Scratch.Allocate(sizeof(FBuiltRange) + NumItems * ItemSize, alignof(FBuiltRange))) FBuiltRange;
	Out->Num = NumItems;
	return Out;
}

FBuiltRange* FBuiltRange::Create(FScratchAllocator& Scratch, uint64 NumItems, SIZE_T ItemSize, const void* Items)
{
	FBuiltRange* Out = Create(Scratch, NumItems, ItemSize);
	FMemory::Memcpy(Out->Data, Items, NumItems * ItemSize);
	return Out;
}

//////////////////////////////////////////////////////////////////////////

FMemberDeclaration MakeNestedRangeDeclaration(FScratchAllocator& Scratch, ESizeType SizeType, FMemberDeclaration InnerRangeMember)
{
	check(InnerRangeMember.NumInnerRanges > 0);
	uint16 NumInnerRanges = IntCastChecked<uint16>(1 + InnerRangeMember.NumInnerRanges);
	FMemberType* InnerRangeTypes = Scratch.AllocateArray<FMemberType>(NumInnerRanges);
	InnerRangeTypes[0] = InnerRangeMember.Type;
	FMemory::Memcpy(&InnerRangeTypes[1], InnerRangeMember.GetInnerRangeTypes().GetData(), InnerRangeMember.NumInnerRanges * sizeof(FMemberType));

	return { FMemberType(SizeType), InnerRangeMember.Type, NumInnerRanges, InnerRangeMember.InnermostId, InnerRangeTypes };
}

//////////////////////////////////////////////////////////////////////////

FBuiltRange* CloneLeaves(FScratchAllocator& Scratch, uint64 Num, const void* InData, SIZE_T LeafSize)
{
	return FBuiltRange::CreateIf(Scratch, Num, LeafSize, InData);
}

//	template<typename FloatType>
//	void NormalizeFloats(FloatType* Values, uint64 Num)
//	{
//		for (uint64 Idx = 0; Idx < Num; ++Idx)
//		{
//			// Reject NaN / INF and ignore negative zero for now
//			checkf(FMath::IsFinite(Values[Idx]), TEXT("Saving NaN or INF isn't supported"));
//		}
//	}
//
//	void NormalizeLeafRange(FUnpackedLeafType Leaf, FBuiltRange& Out)
//	{
//		check(Leaf.Type == ELeafType::Float);
//		if (Leaf.Width == ELeafWidth::B32)
//		{
//			NormalizeFloats(reinterpret_cast<float*>(Out.Data), Out.Num);
//		}
//		else
//		{
//			check(Leaf.Width == ELeafWidth::B64);
//			NormalizeFloats(reinterpret_cast<double*>(Out.Data), Out.Num);
//		}
//	}
//} // namespace Private

//////////////////////////////////////////////////////////////////////////

void FMemberBuilder::AddSuperStruct(FStructId SuperSchema, FBuiltStruct* SuperStruct)
{
	check(SuperStruct);
	check(Members.IsEmpty());
	Members.Emplace(FBuiltMember::MakeSuper(SuperSchema, SuperStruct));
	check(IsSuper(Members[0].Declaration.Type));
}

void FMemberBuilder::BuildSuperStruct(FScratchAllocator& Scratch, const FStructDeclaration& Super, const FDebugIds& Debug)
{
	// If we need to support dense substructs, we need access to struct declaration here 
	// or create an empty super structs that we throw away in BuildAndReset.
	if (Members.IsEmpty() || (Members.Num() == 1 && IsSuper(Members[0].Declaration.Type)))
	{
		return;
	}
	
	FBuiltStruct* OnlyMember = BuildAndReset(Scratch, Super, Debug);
	Members.Emplace(FBuiltMember::MakeSuper(Super.Id, MoveTemp(OnlyMember)));
	check(IsSuper(Members[0].Declaration.Type));
}

FBuiltStruct* FMemberBuilder::BuildAndReset(FScratchAllocator& Scratch, const FStructDeclaration& Declared, const FDebugIds& Debug)
{
#if DO_CHECK
	if (Declared.Occupancy == EMemberPresence::RequireAll)
	{
		checkf(!Declared.Super, TEXT("Bug, dense substructs should fail DeclareStruct() check."));
		checkf(Members.Num() == Declared.NumMembers, TEXT("'%s' requires exactly %d members but %d were added."), *Debug.Print(Declared.Id), Declared.NumMembers, Members.Num());
	}
	
	auto MatchesDeclaration = [](FMemberDeclaration Built, FMemberDeclaration Declared) -> bool
	{
		// For structs, match anything since declared struct schema may be dynamic or type-erased
		if (Built.Type.IsStruct() && Declared.Type.IsStruct())
		{
			return true;
		}
		// For struct ranges, match the range size and nested range sizes, but skip the innermost type and schema
		else if (Built.Type.IsRange() &&
			Built.GetInnerRangeTypes().Last().IsStruct() && Declared.GetInnerRangeTypes().Last().IsStruct())
		{
			return Built.Type == Declared.Type &&
				Algo::Compare(Built.GetInnerRangeTypes().LeftChop(1), Declared.GetInnerRangeTypes().LeftChop(1));
		}
		// Match all fields
		return Built.Type == Declared.Type &&
			Built.InnermostId == Declared.InnermostId &&
			Algo::Compare(Built.GetInnerRangeTypes(), Declared.GetInnerRangeTypes());
	};

	// Verify members were added in declared order and that they match the declared schemas.
	if (int32 Num = Members.Num())
	{
		const bool HasSuper = IsSuper(Members[0].Declaration.Type);
		int32 OrderIdx = 0;
		TConstArrayView<FMemberId> Order = Declared.GetMemberOrder();
		int32 SkipSuper = Declared.Super && HasSuper;
		FDeclarationVisitor DeclaredIt(Declared);
		for (FBuiltMember* It = Members.GetData() + SkipSuper, *End = Members.GetData() + Num; It != End; ++It)
		{
			FBuiltMember& Member = *It;
			for (; OrderIdx < Order.Num() && Order[OrderIdx] != Member.Name; ++OrderIdx)
			{
				(void)DeclaredIt.GrabMember();
			}
			checkf(OrderIdx < Order.Num(),
				TEXT("Member '%s' in '%s' %s."),
				*Debug.Print(Member.Name), *Debug.Print(Declared.Id),
				Order.Contains(Member.Name) ? TEXT("appeared in non-declared order") : TEXT("is undeclared"));

			const FMemberDeclaration DeclaredMember = DeclaredIt.GrabMember();
			checkf(MatchesDeclaration(Member.Declaration, DeclaredMember),
				TEXT("Member '%s' in '%s' is saved as '%s' but the declared schema is '%s'."),
				*Debug.Print(Member.Name), *Debug.Print(Declared.Id),
				*Debug.Print(Member.Declaration), *Debug.Print(DeclaredMember));
			++OrderIdx;
		}
	}
#endif

	uint32 Num = static_cast<uint32>(Members.Num());
	SIZE_T NumBytes = sizeof(FBuiltStruct) + Num * sizeof(FBuiltMember);
	FBuiltStruct* Out = reinterpret_cast<FBuiltStruct*>(Scratch.Allocate(NumBytes, alignof(FBuiltStruct)));
	Out->NumMembers = IntCastChecked<uint16>(Num);
	FMemory::Memcpy(Out->Members, Members.GetData(), Members.NumBytes());

	Members.Reset();

	return Out;
}

//////////////////////////////////////////////////////////////////////////

FBuiltStruct* FDenseMemberBuilder::BuildHomo(const FStructDeclaration& Declaration, FMemberType Leaf, TConstArrayView<FBuiltValue> Values) const
{
	check(Declaration.NumMembers == Values.Num());

	FMemberDeclaration MemberDecl = {Leaf, Leaf};
	const uint32 Num = static_cast<uint32>(Values.Num());
	SIZE_T NumBytes = sizeof(FBuiltStruct) + Num * sizeof(FBuiltMember);
	FBuiltStruct* Out = reinterpret_cast<FBuiltStruct*>(Scratch.Allocate(NumBytes, alignof(FBuiltStruct)));
	Out->NumMembers = static_cast<uint16>(Num);

	const FMemberId* Names = Declaration.MemberNames; 
	for (uint32 Idx = 0; Idx < Num; ++Idx)
	{
		new (Out->Members + Idx) FBuiltMember(Names[Idx], MemberDecl, Values[Idx]);
	}

	return Out;
}

//////////////////////////////////////////////////////////////////////////

template<typename IntType, typename FloatType>
inline IntType CheckFiniteBitCast(FloatType Value)
{
	// Todo: Decide if we should accept, reject or sanitize NaN / INF / -0
	//checkf(FMath::IsFinite(Value), TEXT("Saving NaN or INF isn't supported"));
	return BitCast<IntType>(Value);
}

uint64 ValueCast(float Value)
{
	return CheckFiniteBitCast<uint32>(Value);
}

uint64 ValueCast(double Value)
{ 
	return CheckFiniteBitCast<uint64>(Value);
}

//////////////////////////////////////////////////////////////////////////

template<typename InnerIdType>
static FMemberDeclaration MakeDeclaration(FMemberType Type, InnerIdType InnermostId)
{
	return {Type, Type, 0, FOptionalInnerId(InnermostId), nullptr};
}

FBuiltMember::FBuiltMember(FMemberId Name, FUnpackedLeafType Leaf, FOptionalEnumId Enum, uint64 Value)
: FBuiltMember(Name, MakeDeclaration(Leaf.Pack(), Enum), { .Leaf = Value})
{}

FBuiltMember::FBuiltMember(FMemberId Name, FTypedRange Range)
: FBuiltMember(Name, MoveTemp(Range.Member), { .Range = Range.Values })
{}

FBuiltMember::FBuiltMember(FMemberId Name, FStructId Id, FBuiltStruct* Value)
: FBuiltMember(Name, MakeDeclaration(DefaultStructType, FInnerId(Id)), { .Struct = Value })
{}

FBuiltMember FBuiltMember::MakeSuper(FStructId Id, FBuiltStruct* Value)
{
	return FBuiltMember(NoId, MakeDeclaration(SuperStructType, FInnerId(Id)), { .Struct = Value });
}

//////////////////////////////////////////////////////////////////////////

FTypedRange FStructRangeBuilder::BuildAndReset(FScratchAllocator& Scratch, const FStructDeclaration& Declared, const FDebugIds& Debug)
{
	FTypedRange Out = { MakeStructRangeDeclaration(SizeType, Declared.Id) };

	if (int64 Num = Structs.Num())
	{
		Out.Values = FBuiltRange::Create(Scratch, Structs.Num(), sizeof(FBuiltStruct*));
		FBuiltStruct** OutIt = reinterpret_cast<FBuiltStruct**>(Out.Values->Data);
		for (FMemberBuilder& Struct : Structs)
		{
			*OutIt++ = Struct.BuildAndReset(Scratch, Declared, Debug);
		}
	}		

	return Out;
}

//////////////////////////////////////////////////////////////////////////

FNestedRangeBuilder::~FNestedRangeBuilder()
{
	checkf(Ranges.IsEmpty(), TEXT("Half-built range, forgot to call BuildAndReset() before destruction?"));
}

FTypedRange FNestedRangeBuilder::BuildAndReset(FScratchAllocator& Scratch, ESizeType SizeType)
{
	FBuiltRange* Out = nullptr;
	if (int64 Num = Ranges.Num())
	{
		Out = FBuiltRange::Create(Scratch, Num, sizeof(FBuiltRange*), Ranges.GetData());
		Ranges.Reset();
	}

	return { MakeNestedRangeDeclaration(Scratch, SizeType, Member), Out };
}

} // namespace UE::Ness
