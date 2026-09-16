// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessBindOptional.h"
#include "NessBindContainerHelper.h"
#include "NessPropertyBindingFactories.h" // GUE.Factories->PersistentRanges
#include "NessStringUtil.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

inline void ReadBoolOptionalItem(FSaveRangeContext& Ctx, uint32 ItemSize)
{
	checkf((&Ctx.Request.GetRange<uint8>())[ItemSize] <= uint8(true),
		TEXT("Non-intrusive TOptional::bIsSet should be true or false, but byte at offset %d was %d"), ItemSize, (&Ctx.Request.GetRange<uint8>())[ItemSize]);
	bool bSet = (&Ctx.Request.GetRange<bool>())[ItemSize];
	Ctx.Items.SetAll(bSet ? Ctx.Request.Range : nullptr, uint64(bSet), ItemSize);
}

inline void MakeBoolOptionalItem(FLoadRangeContext& Ctx, uint32 ItemSize)
{
	check((&Ctx.Request.GetRange<uint8>())[ItemSize] <= 1);
	bool& bSet = (&Ctx.Request.GetRange<bool>())[ItemSize];
	bSet = Ctx.Request.NumTotal() > 0;
	Ctx.Items.Set(&Ctx.Request.GetRange<uint8>(), uint64(bSet), ItemSize);
}

static constexpr std::string_view TrivialOptionalName = "TrivialOptional";
template<uint32 ItemSize>
TTrivialOptionalBinding<ItemSize>::TTrivialOptionalBinding()
: IItemRangeBinding(GUE.Names.IndexRangeBindName(ToAnsiView(Concat<TrivialOptionalName, HexString<ItemSize>>)))
{}

template<uint32 ItemSize>
void TTrivialOptionalBinding<ItemSize>::ReadItems(FSaveRangeContext& Ctx) const
{
	ReadBoolOptionalItem(Ctx, ItemSize);
}

template<uint32 ItemSize>
void TTrivialOptionalBinding<ItemSize>::MakeItems(FLoadRangeContext& Ctx) const
{
	MakeBoolOptionalItem(Ctx, ItemSize);
}

// FOptionalBindings (NessBindOptional.h) constructs these as members, from other translation
// units, so their out-of-line methods must be explicitly instantiated here where they're defined.
template struct TTrivialOptionalBinding<1>;
template struct TTrivialOptionalBinding<2>;
template struct TTrivialOptionalBinding<4>;
template struct TTrivialOptionalBinding<8>;
template struct TTrivialOptionalBinding<12>;
template struct TTrivialOptionalBinding<16>;
template struct TTrivialOptionalBinding<24>;
template struct TTrivialOptionalBinding<32>;

struct FTrivialOptionalBinding : FRefCountedItemRangeBinding
{
	const uint32 ItemSize;
	explicit FTrivialOptionalBinding(uint32 Size) : FRefCountedItemRangeBinding(GUE.Typenames.TrivialOptional), ItemSize(Size) {}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override { ReadBoolOptionalItem(Ctx, ItemSize); }
	virtual void MakeItems(FLoadRangeContext& Ctx) const override { MakeBoolOptionalItem(Ctx, ItemSize); }
};

struct FOptionalBindingBase : FRefCountedItemRangeBinding
{
	const FProperty*	Inner;
	const uint32		ItemSize;
	const bool			bConstructor;
	const bool			bDestructor;

	explicit FOptionalBindingBase(const FProperty* In, FConcreteTypenameId BindName)
	: FRefCountedItemRangeBinding(BindName)
	, Inner(In)
	, ItemSize(In->GetElementSize())
	, bConstructor(HasConstructor(In))
	, bDestructor(HasDestructor(In))
	{}

	void InitItem(void* Value) const
	{
		if (bConstructor)
		{
			ConstructValue(Inner, Value);
		}
		else
		{
			FMemory::Memzero(Value, ItemSize);
		}
	}
};

struct FIntrusiveOptionalBinding : FOptionalBindingBase
{
	explicit FIntrusiveOptionalBinding(const FProperty* In)
	: FOptionalBindingBase(In, GUE.Typenames.IntrusiveOptional)
	{}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		bool bSet = Inner->IsIntrusiveOptionalValueSet(Ctx.Request.Range);
		Ctx.Items.SetAll(bSet ? Ctx.Request.Range : nullptr, uint64(bSet), ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		uint8* Value = &Ctx.Request.GetRange<uint8>();
		Inner->ClearIntrusiveOptionalValue(Value);

		if (Ctx.Request.NumTotal() > 0)
		{
			InitItem(Value);
			Ctx.Items.Set(Value, 1, ItemSize);
		}
		else
		{
			Ctx.Items.Set(nullptr, 0, ItemSize);
		}
	}
};

struct FNonIntrusiveOptionalBinding : FOptionalBindingBase
{
	explicit FNonIntrusiveOptionalBinding(const FProperty* In)
	: FOptionalBindingBase(In, GUE.Typenames.NonIntrusiveOptional)
	{}

	virtual void ReadItems(FSaveRangeContext& Ctx) const override
	{
		ReadBoolOptionalItem(Ctx, ItemSize);
	}

	virtual void MakeItems(FLoadRangeContext& Ctx) const override
	{
		uint8* Value = &Ctx.Request.GetRange<uint8>();
		bool& bSet = reinterpret_cast<bool&>(Value[ItemSize]);
		if (bDestructor && bSet)
		{
			DestroyValue(Inner, Value);
		}

		bSet = Ctx.Request.NumTotal() > 0;
		if (bSet)
		{
			InitItem(Value);
			Ctx.Items.Set(Value, 1, ItemSize);
		}
		else
		{
			Ctx.Items.Set(nullptr, 0, ItemSize);
		}
	}
};

FOptionalBindings::~FOptionalBindings()
{
	for (TPair<FParameterBinding, FRefCountedItemRangeBinding*>& Cached : Bindings)
	{
		FMemory::Free(Cached.Value);
	}
}

IItemRangeBinding* FOptionalBindings::BindNew(FProperty* Inner, bool& bOutAllocated)
{
	static_assert(std::is_trivially_destructible_v<FIntrusiveOptionalBinding>);
	static_assert(std::is_trivially_destructible_v<FNonIntrusiveOptionalBinding>);
	static_assert(std::is_trivially_destructible_v<FTrivialOptionalBinding>);

	bOutAllocated = true;
	if (Inner->HasIntrusiveUnsetOptionalState())
	{
		return new FIntrusiveOptionalBinding(Inner);
	}
	if (HasConstructor(Inner) || HasDestructor(Inner))
	{
		return new FNonIntrusiveOptionalBinding(Inner);
	}

	bOutAllocated = false;
	switch (Inner->GetElementSize())
	{
		case 1:		return &Trivial1;
		case 2:		return &Trivial2;
		case 4:		return &Trivial4;
		case 8:		return &Trivial8;
		case 12:	return &Trivial12;
		case 16:	return &Trivial16;
		case 24:	return &Trivial24;
		case 32:	return &Trivial32;
		default:
			bOutAllocated = true;
			return new FTrivialOptionalBinding(Inner->GetElementSize());
	}
}

FRangeBinding FOptionalBindings::Bind(FProperty* Inner, FMemberBinding Key)
{
	check(Key.Offset == 0);

	if (FRefCountedItemRangeBinding** Cached = Bindings.Find(FParameterBinding(Key)))
	{
		++(*Cached)->RefCount;
		return FRangeBinding(**Cached, ESizeType::Uni);
	}

	// Todo: captures Inner for ctor/dtor and intrusive state,
	// should own a duplicate to survive the creating class
	bool bAllocated = true;
	IItemRangeBinding* Out = BindNew(Inner, /* out */ bAllocated);
	if (Key.RangeBindings.Num())
	{
		Key.RangeBindings = GUE.Factories->PersistentRanges.Clone(Key.RangeBindings);
	}
	// if allocated track it in the bindings list
	if (bAllocated)
	{
		Bindings.Emplace(Key, static_cast<FRefCountedItemRangeBinding*>(Out));
	}
	return FRangeBinding(*Out, ESizeType::Uni);
}

void FOptionalBindings::Unbind(FRangeMemberBinding Member, FProperty* Inner)
{
	// Reconstruct the cache key from the member's inner shape,
	// HashSkipOffset only reads the innermost type/id and the inner range bindings
	FMemberBinding Key(0);
	Key.InnermostType = Member.InnerTypes[Member.NumRanges - 1];
	Key.InnermostId = Member.InnermostId;
	Key.RangeBindings = MakeArrayView(Member.RangeBindings + 1, Member.NumRanges - 1);

	FRefCountedItemRangeBinding** Cached = Bindings.Find(FParameterBinding(Key));
	if (Cached && --(*Cached)->RefCount == 0)
	{
		// Todo: Leak
		//FMemory::Free(*Cached);
		Bindings.Remove(FParameterBinding(Key));
	}
}

} // namespace UE::Ness
