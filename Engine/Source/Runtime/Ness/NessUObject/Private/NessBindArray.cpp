// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindArray.h"
#include "NessBindContainerHelper.h"
#include "NessPropertyBindingFactories.h" // GUE.Factories->BindScratch
#include "NessUObjectBindingsInternal.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

FArrayPropertyInfo::FArrayPropertyInfo(FArrayProperty* Property)
: bFreezable(!!(Property->ArrayFlags & EArrayPropertyFlags::UsesMemoryImageAllocator))
, bDestructor(HasDestructor(Property->Inner))
, bConstructor(HasConstructor(Property->Inner))
, ItemAlign(Property->Inner->GetMinAlignment())
, ItemSize(Property->Inner->GetElementSize())
{}

// Cacheable FArrayProperty binding
template<class ScriptArray>
struct TTrivialArrayBinding : FRefCountedItemRangeBinding
{
	const FArrayPropertyInfo Info;

	TTrivialArrayBinding(FArrayPropertyInfo InFo, FConcreteTypenameId BindName = GUE.Typenames.TrivialArray)
	: FRefCountedItemRangeBinding(BindName)
	, Info(InFo) {}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		const ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();
		Ctx.Items.SetAll(Array.GetData(), static_cast<uint64>(Array.Num()), Info.ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();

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
template<class ScriptArray>
struct TNonTrivialArrayBinding : TTrivialArrayBinding<ScriptArray>
{
	const FProperty* Inner;

	using TTrivialArrayBinding<ScriptArray>::Info;

	TNonTrivialArrayBinding(FArrayPropertyInfo InFo, const FProperty* InNer)
	: TTrivialArrayBinding<ScriptArray>(InFo, GUE.Typenames.NonTrivialArray)
	, Inner(InNer)
	{}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		ScriptArray& Array = Ctx.Request.GetRange<ScriptArray>();

		int32 NumDestroy = Info.bDestructor * Array.Num();
		DestroyValues(Inner, static_cast<uint8*>(Array.GetData()), NumDestroy, Info.ItemSize);

		uint64 NewNum = Ctx.Request.NumTotal();
		Array.SetNumUninitialized(static_cast<int32>(NewNum), Info.ItemSize, Info.ItemAlign);
		InitItems(NewNum, Array.GetData());

		Ctx.Items.Set(Array.GetData(), NewNum, Info.ItemSize);
	}

	inline void InitItems(uint64 Num, void* Items) const
	{
		if (Info.bConstructor)
		{
			ConstructValues(Inner, static_cast<uint8*>(Items), IntCastChecked<int32>(Num), Info.ItemSize);
		}
		else if (Num)
		{
			FMemory::Memzero(Items, Num * Info.ItemSize);
		}
	}
};

template<ELeafType Type, ELeafWidth Width>
TLeafArrayBinding<Type, Width>::TLeafArrayBinding()
: ILeafRangeBinding(GUE.Typenames.LeafArray)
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
	: FRefCountedItemRangeBinding(GUE.Typenames.StaticArray)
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

FArrayPropertyBindings::~FArrayPropertyBindings()
{
	for (TPair<FArrayPropertyInfo, FRefCountedItemRangeBinding*>& Cached : Trivials)
	{
		FMemory::Free(Cached.Value);
	}
	for (TPair<uint64, FRefCountedItemRangeBinding*>& Cached : LargeStaticArrays)
	{
		FMemory::Free(Cached.Value);
	}
}

template<typename ScriptArray>
FRefCountedItemRangeBinding* FArrayPropertyBindings::CreateTrivial(FArrayPropertyInfo Info)
{
	static_assert(std::is_trivially_destructible_v<TTrivialArrayBinding<ScriptArray>>);
	return Trivials.Emplace(Info, new TTrivialArrayBinding<ScriptArray>(Info));
}

template<typename ScriptArray>
IItemRangeBinding* FArrayPropertyBindings::CreateNonTrivial(FArrayPropertyInfo Info, FProperty* Inner)
{
	static_assert(std::is_trivially_destructible_v<TNonTrivialArrayBinding<ScriptArray>>);
	IItemRangeBinding* Out = new TNonTrivialArrayBinding<ScriptArray>(Info, Inner);
	return Out;
}

FRangeBinding FArrayPropertyBindings::RangeBindTrivial(FArrayPropertyInfo Info, uint64 InnerCastFlags)
{
	if (HasAny<LeafMask>(InnerCastFlags) && !Info.bFreezable)
	{
		uint32 SizeIdx = FMath::FloorLog2NonZero(Info.ItemSize);
		check(SizeIdx < 4);

		// Note that we throw away enum schema, only size not needed to load/save enums
		if (HasAny<IntSMask | IntUMask | CASTCLASS_FEnumProperty>(InnerCastFlags))
		{
			return Integers[HasAny<IntSMask>(InnerCastFlags)][SizeIdx];
		}

		check(HasAny<CASTCLASS_FFloatProperty | CASTCLASS_FDoubleProperty | CASTCLASS_FBoolProperty >(InnerCastFlags));
		const ILeafRangeBinding& Binding = HasAny<CASTCLASS_FBoolProperty>(InnerCastFlags)
			? DownCast(Bool) : (HasAny<CASTCLASS_FFloatProperty>(InnerCastFlags) ? DownCast(Float) : Double);
		return FRangeBinding(Binding, SizeType);
	}
	else if (FRefCountedItemRangeBinding** Cached = Trivials.Find(Info))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, SizeType);
	}

	FRefCountedItemRangeBinding* New = Info.bFreezable	? CreateTrivial<FFreezableScriptArray>(Info)
														: CreateTrivial<FScriptArray>(Info);
	return FRangeBinding(*New, SizeType);
}

FRangeBinding FArrayPropertyBindings::RangeBindNonTrivial(FArrayPropertyInfo Info, FProperty* Inner)
{
	// Todo: Ownership, Cache and share per shape instead of per property
	// by making FProperty ctor/dtor extractable, currently unique
	IItemRangeBinding* Out = Info.bFreezable
		? CreateNonTrivial<FFreezableScriptArray>(Info, Inner)
		: CreateNonTrivial<FScriptArray>(Info, Inner);
	return FRangeBinding(*Out, ESizeType::S32);
}

FRangeBinding FArrayPropertyBindings::RangeBindLargeStaticArray(uint32 Num, uint32 Stride, bool bAddSchemaRef)
{
	uint64 Key = static_cast<uint64>(Num) << 32 | Stride;
	if (FRefCountedItemRangeBinding** Cached = LargeStaticArrays.Find(Key))
	{
		(*Cached)->RefCount += bAddSchemaRef;
		return FRangeBinding(**Cached, ESizeType::U32);
	}

	// A cache miss implies no live wrapper schema references this shape yet
	check(bAddSchemaRef);
	static_assert(std::is_trivially_destructible_v<FLargeStaticArrayBinding>);
	FRefCountedItemRangeBinding* New = new FLargeStaticArrayBinding(Num, Stride);
	LargeStaticArrays.Emplace(Key, New);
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
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		//IItemRangeBinding* Binding = const_cast<IItemRangeBinding*>(&RangeMember.RangeBindings[0].AsItemBinding());
		//FMemory::Free(Binding);
	}
	// Shared leaf bindings are factory members and never released
	else if (!HasAny<LeafMask>(Inner->GetCastFlags()) || Info.bFreezable)
	{
		FRefCountedItemRangeBinding*& Cached = Trivials.FindChecked(Info);
		if (--Cached->RefCount == 0)
		{
			// Todo: leak, load plans reference the binding directly and blueprint regeneration
			// drops mid-load, corrupting live batches. Leak it until load plans are handled
			//FMemory::Free(Cached);
			Trivials.Remove(Info);
		}
	}
}

void FArrayPropertyBindings::UnbindBindStaticArray(FBindId StaticArrayId, uint32 ArrayDim, uint32 ElementSize)
{
	// if the array dim is bigger than the max member declaration
	// then the static array will be bound as a struct with one range binding
	// otherwise it will be bound a regular struct with members which simply needs to be dropped
	if (ArrayDim > FStructDeclaration::MaxMembers)
	{
		uint64 Key = static_cast<uint64>(ArrayDim) << 32 | ElementSize;
		RangeUnbindLargeStaticArray(Key);
	}
	GUE.Schemas.DropStruct(StaticArrayId);
}

void FArrayPropertyBindings::RangeUnbindLargeStaticArray(uint64 Key)
{
	FRefCountedItemRangeBinding*& Cached = LargeStaticArrays.FindChecked(Key);
	if (--Cached->RefCount == 0)
	{
		// Todo: leak, load plans reference the binding directly and blueprint regeneration
		// drops mid-load, corrupting live batches. Leak it until load plans are handled
		//FMemory::Free(Cached);
		LargeStaticArrays.Remove(Key);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

static FType MakeInnermostParameter(FMemberBindType Type, FOptionalInnerId Id)
{
	if (!Id)
	{
		return GUE.Names.MakeLeafParameter(ToLeafType(Type.AsLeaf()));
	}
	return Type.IsStruct() ? GUE.Names.Resolve(Id.Get().AsStruct()) : GUE.Names.Resolve(Id.Get().AsEnum());
}

static FType MakeRangeParameter(FType T, ESizeType MaxSize)
{
	FType R = GUE.Names.MakeRangeParameter(MaxSize);
	return GUE.Names.MakeAnonymousParametricType({T, R});
}

// e.g. float[3] -> static_array<f32, 3>
static FType MakeStaticArrayTypename(const FMemberBinding& Element, uint64 Extent)
{
	check(Element.RangeBindings.Num() <= 1);

	FType StaticArray = { NoId, FTypenameId(GUE.Typenames.StaticArray) };
	FType T = MakeInnermostParameter(Element.InnermostType, Element.InnermostId);
	T = Element.RangeBindings.IsEmpty() ? T : MakeRangeParameter(T, Element.RangeBindings[0].GetSizeType());
	FType N = { NoId, FTypenameId(GUE.Names.IndexTypenameDecimal(Extent)) };

	return GUE.Names.MakeParametricType(StaticArray, {T, N});
}

// Wraps a static array property in a synthetic struct schema to enable delta-serialization
// @pre Element.Offset == 0
FDualStructId FArrayPropertyBindings::BindStaticArray(FMemberBinding Element, uint32 ArrayDim, uint32 ElementSize)
{
	FType StaticArrayType = MakeStaticArrayTypename(Element, ArrayDim);
	FDualStructId StaticArrayId{GUE.Names.IndexStruct(StaticArrayType)};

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
	TConstArrayView<FMemberId> Numerals = GUE.Names.IndexMemberNumerals(IntCastChecked<uint16>(Elements.Num()));
	FStructSpec Spec = {StaticArrayId, NoId, 0, EMemberPresence::AllowSparse, Numerals, { ElemSpecs }};
	// Outer schema now drop its inner binding
	GUE.Schemas.BindStruct(StaticArrayId, Elements, Spec);

	return StaticArrayId;
}

} // namespace UE::Ness
