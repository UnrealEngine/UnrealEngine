// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindArray.h"
#include "NessBindContainerHelper.h"
#include "NessCastUE.h"
#include "NessPropertyBindingFactories.h" // GUE.Factories->BindScratch
#include "NessUObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace Ness::UE
{

////////////////////////////////////////////////////////////////////////////////////////////////

FArrayPropertyInfo::FArrayPropertyInfo(FArrayProperty* Property)
: bDestructor(HasDestructor(Property->Inner))
, bConstructor(HasConstructor(Property->Inner))
, ItemAlign(Property->Inner->GetMinAlignment())
, ItemSize(Property->Inner->GetElementSize())
{}

// Cacheable FArrayProperty binding
struct FTrivialArrayBinding : FRefCountedItemRangeBinding
{
	const FArrayPropertyInfo Info;

	FTrivialArrayBinding(FArrayPropertyInfo InFo, FConcreteTypenameId BindName = GIds.Ranges.TrivialArray)
	: FRefCountedItemRangeBinding(BindName)
	, Info(InFo) {}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();
		Ctx.Items.SetAll(Array.GetData(), static_cast<uint64>(Array.Num()), Info.ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();

		int32 NewNum = static_cast<int32>(Ctx.Request.NumTotal());
		Array.SetNumUninitialized(NewNum, Info.ItemSize, Info.ItemAlign);
		if (NewNum)
		{
			FMemory::Memzero(Array.GetData(), NumBytes(NewNum, Info.ItemSize));
		}

		Ctx.Items.Set(Array.GetData(), static_cast<uint64>(NewNum), Info.ItemSize);
	}
};

// Currently can't extract constructor/destructor function pointers from FProperty, which
// requires keeping FProperty* and prevents range binding reuse, @see FArrayPropertyBindings::RangeBindNonTrivial()
struct FNonTrivialArrayBinding : FTrivialArrayBinding
{
	const TUniquePtr<FProperty> Inner;

	FNonTrivialArrayBinding(FArrayPropertyInfo InInfo, const FProperty* In)
	: FTrivialArrayBinding(InInfo, GIds.Ranges.NonTrivialArray)
	, Inner(DuplicateProperty(In))
	{}
	virtual ~FNonTrivialArrayBinding() = default;

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		FScriptArray& Array = Ctx.Request.GetRange<FScriptArray>();

		int32 NumDestroy = Info.bDestructor * Array.Num();
		DestroyValues(Inner.Get(), static_cast<uint8*>(Array.GetData()), NumDestroy, Info.ItemSize);

		uint64 NewNum = Ctx.Request.NumTotal();
		Array.SetNumUninitialized(static_cast<int32>(NewNum), Info.ItemSize, Info.ItemAlign);
		InitItems(NewNum, Array.GetData());

		Ctx.Items.Set(Array.GetData(), NewNum, Info.ItemSize);
	}

	inline void InitItems(uint64 Num, void* Items) const
	{
		if (Info.bConstructor)
		{
			ConstructValues(Inner.Get(), static_cast<uint8*>(Items), IntCastChecked<int32>(Num), Info.ItemSize);
		}
		else if (Num)
		{
			FMemory::Memzero(Items, Num * Info.ItemSize);
		}
	}
};

template<ELeafType Type, ELeafWidth Width>
TLeafArrayBinding<Type, Width>::TLeafArrayBinding()
: ILeafRangeBinding(GIds.Ranges.LeafArray)
{}

template<ELeafType Type, ELeafWidth Width>
void TLeafArrayBinding<Type, Width>::SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const
{
	const FScriptArray& Array = *static_cast<const FScriptArray*>(Range);
	if (int32 Num = Array.Num())
	{
		void* Dst = Out.AllocateNonEmptyRange(Num, Width);
		FMemory::Memcpy(Dst, Array.GetData(), NumBytes(Num));
	}
}

template<ELeafType Type, ELeafWidth Width>
void TLeafArrayBinding<Type, Width>::LoadLeaves(void* Range, FLeafRangeLoadView Leaves) const
{
	FScriptArray& Array = *static_cast<FScriptArray*>(Range);
	Array.SetNumUninitialized(static_cast<int32>(Leaves.Num()), LeafSize, LeafSize);
	Leaves.AsBitCast<Type, Width>().Copy(Array.GetData(), NumBytes(Array.Num()));
}

template<ELeafType Type, ELeafWidth Width>
bool TLeafArrayBinding<Type, Width>::DiffLeaves(const void* RangeA, const void* RangeB) const
{
	const FScriptArray& A = *static_cast<const FScriptArray*>(RangeA);
	const FScriptArray& B = *static_cast<const FScriptArray*>(RangeB);
	return Diff(A.Num(), B.Num(), A.GetData(), B.GetData(), LeafSize);
}

struct FLargeStaticArrayBinding : FRefCountedItemRangeBinding
{
	uint32 Num;
	uint32 Stride;

	FLargeStaticArrayBinding(uint32 InNum, uint32 InStride)
	: FRefCountedItemRangeBinding(GIds.Ranges.StaticArray)
	, Num(InNum)
	, Stride(InStride)
	{}

	virtual void				ReadItems(FSaveRangeContext& Ctx) const override	{ Ctx.Items.SetAll(Ctx.Request.Range, Num, Stride); }
	virtual void				MakeItems(FLoadRangeContext& Ctx) const override	{ Ctx.Items.Set(&Ctx.Request.GetRange<uint8>(), Num, Stride); }
};

// FArrayPropertyBindings (NessBindArray.h) constructs these as members, from other translation
// units, so their out-of-line methods must be explicitly instantiated here where they're defined.
template struct TLeafArrayBinding<ELeafType::Bool, ELeafWidth::B8>;
template struct TLeafArrayBinding<ELeafType::Float, ELeafWidth::B32>;
template struct TLeafArrayBinding<ELeafType::Float, ELeafWidth::B64>;
template struct TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B8>;
template struct TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B16>;
template struct TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B32>;
template struct TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B64>;
template struct TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B8>;
template struct TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B16>;
template struct TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B32>;
template struct TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B64>;

FArrayPropertyBindings::~FArrayPropertyBindings() = default;

FRefCountedItemRangeBinding* FArrayPropertyBindings::CreateTrivial(FArrayPropertyInfo Info)
{
	return Trivials.Emplace(Info, MakeUnique<FTrivialArrayBinding>(Info)).Get();
}

IItemRangeBinding* FArrayPropertyBindings::CreateNonTrivial(FArrayPropertyInfo Info, FProperty* Inner)
{
	IItemRangeBinding* Out = new FNonTrivialArrayBinding(Info, Inner);
	return Out;
}

FRangeBinding FArrayPropertyBindings::RangeBindTrivial(FArrayPropertyInfo Info, uint64 InnerCastFlags)
{
	if (HasAny<LeafMask>(InnerCastFlags))
	{
		uint32 SizeIdx = FMath::FloorLog2NonZero(Info.ItemSize);
		check(SizeIdx < 4);

		// Note that we throw away enum schema, only size not needed to load/save enums
		if (HasAny<IntSMask | IntUMask | CASTFIELD_FEnumProperty>(InnerCastFlags))
		{
			return Integers[HasAny<IntSMask>(InnerCastFlags)][SizeIdx];
		}

		check(HasAny<CASTFIELD_FFloatProperty | CASTFIELD_FDoubleProperty | CASTFIELD_FBoolProperty >(InnerCastFlags));
		const ILeafRangeBinding& Binding = HasAny<CASTFIELD_FBoolProperty>(InnerCastFlags)
			? DownCast(Bool) : (HasAny<CASTFIELD_FFloatProperty>(InnerCastFlags) ? DownCast(Float) : Double);
		return FRangeBinding(Binding, SizeType);
	}
	else if (TUniquePtr<FRefCountedItemRangeBinding>* Cached = Trivials.Find(Info))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, SizeType);
	}

	FRefCountedItemRangeBinding* New = CreateTrivial(Info);
	return FRangeBinding(*New, SizeType);
}

FRangeBinding FArrayPropertyBindings::RangeBindNonTrivial(FArrayPropertyInfo Info, FProperty* Inner)
{
	// Todo: Ownership, Cache and share per shape instead of per property
	// by making FProperty ctor/dtor extractable, currently unique
	IItemRangeBinding* Out = CreateNonTrivial(Info, Inner);
	return FRangeBinding(*Out, ESizeType::S32);
}

FRangeBinding FArrayPropertyBindings::RangeBindLargeStaticArray(uint32 Num, uint32 Stride, bool bAddSchemaRef)
{
	uint64 Key = static_cast<uint64>(Num) << 32 | Stride;
	if (TUniquePtr<FRefCountedItemRangeBinding>* Cached = LargeStaticArrays.Find(Key))
	{
		(*Cached)->RefCount += bAddSchemaRef;
		return FRangeBinding(**Cached, ESizeType::U32);
	}

	// A cache miss implies no live wrapper schema references this shape yet
	check(bAddSchemaRef);
	FRefCountedItemRangeBinding* New = LargeStaticArrays.Emplace(Key, MakeUnique<FLargeStaticArrayBinding>(Num, Stride)).Get();
	return FRangeBinding(*New, ESizeType::U32);
}

FRangeBinding FArrayPropertyBindings::RangeBind(FArrayProperty* Property)
{
	FProperty* Inner = Property->Inner;
	FArrayPropertyInfo Info(Property);
	if (Info.IsTrivial())
	{
		return RangeBindTrivial(Info, Inner->GetCastFlags());
	}
	return RangeBindNonTrivial(Info, Inner);
}

void FArrayPropertyBindings::RangeUnbind(FRangeMemberBinding RangeMember, FArrayProperty* Property)
{
	// Todo: remove FProperty need

	FProperty* Inner = Property->Inner;
	uint64 InnerCastFlags = Inner->GetCastFlags();
	FArrayPropertyInfo Info(Property);
	if (!Info.IsTrivial())
	{
		// Non Trivials are unique and not shared, so there is no refcount to drop
		const IItemRangeBinding& Binding = RangeMember.RangeBindings[0].AsItemBinding();
		GUE.Factories->ExpiredBindings.Push(TUniquePtr<FRefCountedItemRangeBinding>(
			const_cast<FRefCountedItemRangeBinding*>(static_cast<const FRefCountedItemRangeBinding*>(&Binding))));
	}
	// Shared leaf bindings are factory members and never released
	else if (!HasAny<LeafMask>(Inner->GetCastFlags()))
	{
		TUniquePtr<FRefCountedItemRangeBinding>& Cached = Trivials.FindChecked(Info);
		if (--Cached->RefCount == 0)
		{
			GUE.Factories->ExpiredBindings.Push(MoveTemp(Cached));
			Trivials.Remove(Info);
		}
	}
}

void FArrayPropertyBindings::UnbindStaticArray(FBindId StaticArrayId, uint32 ArrayDim, uint32 ElementSize)
{
	// The wrapper schema is dropped first, its footer references the range binding
	GUE.Schemas.DropStruct(StaticArrayId);

	// if the array dim is bigger than the max member declaration
	// then the static array will be bound as a struct with one range binding
	// otherwise it will be bound a regular struct with members which simply needs to be dropped
	// The range binding ref counts wrapper schemas, so it is only released once the schema is gone
	if (ArrayDim > FStructDeclaration::MaxMembers && !GUE.Schemas.FindStruct(StaticArrayId))
	{
		uint64 Key = static_cast<uint64>(ArrayDim) << 32 | ElementSize;
		RangeUnbindLargeStaticArray(Key);
	}
}

void FArrayPropertyBindings::RangeUnbindLargeStaticArray(uint64 Key)
{
	TUniquePtr<FRefCountedItemRangeBinding>& Cached = LargeStaticArrays.FindChecked(Key);
	if (--Cached->RefCount == 0)
	{
		GUE.Factories->ExpiredBindings.Push(MoveTemp(Cached));
		LargeStaticArrays.Remove(Key);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

static FType MakeInnermostParameter(FMemberBindType Type, FOptionalInnerId Id)
{
	if (!Id)
	{
		return GIds.Indexer.MakeLeafParameter(ToLeafType(Type.AsLeaf()));
	}
	return Type.IsStruct() ? GIds.Indexer.Resolve(Id.Get().AsStruct()) : GIds.Indexer.Resolve(Id.Get().AsEnum());
}

static FType MakeRangeParameter(FType T, ESizeType MaxSize)
{
	FType R = GIds.Indexer.MakeRangeParameter(MaxSize);
	return GIds.Indexer.MakeAnonymousParametricType({T, R});
}

// e.g. float[3] -> static_array<f32, 3>
static FType MakeStaticArrayTypename(const FMemberBinding& Element, uint64 Extent)
{
	check(Element.RangeBindings.Num() <= 1);

	FType StaticArray = { NoId, FTypenameId(GIds.Ranges.StaticArray) };
	FType T = MakeInnermostParameter(Element.InnermostType, Element.InnermostId);
	T = Element.RangeBindings.IsEmpty() ? T : MakeRangeParameter(T, Element.RangeBindings[0].GetSizeType());
	FType N = { NoId, FTypenameId(GIds.Indexer.IndexTypenameDecimal(Extent)) };

	return GIds.Indexer.MakeParametricType(StaticArray, {T, N});
}

// Wraps a static array property in a synthetic struct schema to enable delta-serialization
// @pre Element.Offset == 0
FDualStructId FArrayPropertyBindings::BindStaticArray(FMemberBinding Element, uint32 ArrayDim, uint32 ElementSize)
{
	FType StaticArrayType = MakeStaticArrayTypename(Element, ArrayDim);
	FDualStructId StaticArrayId{GIds.Indexer.IndexStruct(StaticArrayType)};

	// Only a newly created wrapper schema captures the range binding in its footer,
	// re-binds increfs the existing schema and its footer reference
	const bool bNewWrapper = !GUE.Schemas.FindStruct(StaticArrayId);

	TArray<FMemberBinding, TInlineAllocator<64>> Elements;
	if (ArrayDim > FStructDeclaration::MaxMembers)
	{
		// Create range binding that isn't delta-serializable
		//
		// Could generate nested numeral structs instead. Unsure if automatic
		// per-element delta serialization for massive arrays is desirable.
		//
		// To delta-serialize massive arrays, custom-bind the owning struct
		// and implement delta serialization manually

		FRangeBinding ItemBinding = RangeBindLargeStaticArray(ArrayDim, ElementSize, bNewWrapper);
		Element.RangeBindings = GUE.Factories->BindScratch.Clone(ItemBinding, Element.RangeBindings);

		Elements.Add(Element);
	}
	else
	{
		Elements.Init(Element, ArrayDim);
		uint64 Offset = 0;
		for (FMemberBinding& Elem : Elements)
		{
			Elem.Offset = Offset;
			Offset += ElementSize;
		}
	}

	// Specify and bind struct
	TArray<FMemberSpec, TInlineAllocator<64>> ElemSpecs;
	ElemSpecs.Init(ToSpec(Elements[0]), Elements.Num());
	TConstArrayView<FMemberId> Numerals = GIds.Indexer.IndexMemberNumerals(IntCastChecked<uint16>(Elements.Num()));
	FStructSpec Spec = {StaticArrayId, NoId, 0, EMemberPresence::AllowSparse, Numerals, { ElemSpecs }};
	// Outer schema now drop its inner binding
	GUE.Schemas.BindStruct(StaticArrayId, Elements, Spec);

	return StaticArrayId;
}

} // namespace Ness::UE
