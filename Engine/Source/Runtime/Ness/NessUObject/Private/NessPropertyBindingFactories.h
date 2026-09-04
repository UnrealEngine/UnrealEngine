// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessUObjectRuntime.h"
#include "Algo/Compare.h"
#include "Containers/AnsiString.h"
#include "Containers/PagedArray.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "Hash/xxhash.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectMacros.h"

#define UE_API NESSUOBJECT_API

class FArrayProperty;
class FField;
class FInterfaceProperty;
class FMapProperty;
class FMulticastSparseDelegateProperty;
class FOptionalProperty;
class FProperty;
class FSetProperty;

namespace UE::Ness
{

struct FInnerPropertyId;
struct FMapMemberBindings;

////////////////////////////////////////////////////////////////////////////////////////////////

inline uint32 HashRangeBindings(TConstArrayView<FRangeBinding> In)
{
	return static_cast<uint32>(FXxHash64::HashBuffer(In.GetData(), In.NumBytes()).Hash);
}

inline uint32 HashSkipOffset(FMemberBinding In)
{
	uint32 Out = HashCombineFast(GetTypeHash(In.InnermostId), GetTypeHash(In.InnermostType));
	return In.RangeBindings.IsEmpty() ? Out : HashCombineFast(Out, HashRangeBindings(In.RangeBindings));
}

inline bool EqSkipOffset(FMemberBinding A, FMemberBinding B)
{
	return A.InnermostType == B.InnermostType && A.InnermostId == B.InnermostId && Algo::Compare(A.RangeBindings, B.RangeBindings);
}

// Helper to cache various property bindings instead of a TMap KeyFunc
struct FParameterBinding : FMemberBinding
{
	friend uint32 GetTypeHash(FParameterBinding In) { return HashSkipOffset(In); };
	inline bool operator==(FParameterBinding O) const { return EqSkipOffset(*this, O); }
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FRefCountedItemRangeBinding : IItemRangeBinding
{
	int32	RefCount = 1;

	using IItemRangeBinding::IItemRangeBinding;
};

struct FRefCountedCustomBinding : ICustomBinding
{
	int32	RefCount = 1;
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Type-erased just enough to call LeafPropertyHash / LeafPropertyIdentical and FLeafRangeLoadView::As/AsBitcast
enum class EPropertyKind : uint8 { Range, Struct, Bool, U8, U16, U32, U64, F32, F64 };

////////////////////////////////////////////////////////////////////////////////////////////////

// Persists cloned FRangeBinding arrays for cached member bindings
class FRangeBindingAllocator
{
public:
	TConstArrayView<FRangeBinding> Clone(FRangeBinding Head, TConstArrayView<FRangeBinding> Tail)
	{
		if (Tail.Num() == 0)
		{
			return MakeArrayView(&Ranges.Add_GetRef(Head), 1);
		}

		// Ensure contiguous out range by padding up with dummy tail slice
		static constexpr uint32 PageMax = decltype(Ranges)::MaxPerPage();
		const int32 OutNum = 1 + Tail.Num();
		check(OutNum <= PageMax);
		const int32 NewPages = Align(Ranges.Num() + OutNum, PageMax) / PageMax;
		if (NewPages > Ranges.NumPages() && !Ranges.IsEmpty())
		{
			int32 NumPad = Align(Ranges.Num(), PageMax) - Ranges.Num();
			Ranges.Append(Tail.Slice(0, NumPad));
			check(Ranges.Num() % PageMax == 0);
		}

		const FRangeBinding* OutData = &Ranges.Add_GetRef(Head);
		Ranges.Append(Tail);
		return MakeArrayView(OutData, OutNum);
	}

	TConstArrayView<FRangeBinding> Clone(TConstArrayView<FRangeBinding> Src)
	{
		if (Src.Num())
		{
			return Clone(Src[0], Src.RightChop(1));
		}
		return {};
	}

	void Reset()
	{
		Ranges.Reset();
	}

	void Empty()
	{
		Ranges.Empty();
	}

private:
	TPagedArray<FRangeBinding, 1024> Ranges;
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Helps cache array property range bindings
struct FArrayPropertyInfo
{
	explicit FArrayPropertyInfo(FArrayProperty* Property);

	union
	{
		struct
		{
			uint32	bFreezable : 1;
			uint32	bDestructor : 1;
			uint32	bConstructor : 1;
			uint32	ItemAlign : 29;
		};
		uint32		Int;
	};
	uint32			ItemSize;

	bool			IsTrivial() const						{ return !bDestructor && !bConstructor; }
	bool			operator==(FArrayPropertyInfo O) const	{ return Int == O.Int && ItemSize == O.ItemSize; }
	friend uint32	GetTypeHash(FArrayPropertyInfo I)		{ return HashCombineFast(I.Int, I.ItemSize); };
};
static_assert(sizeof(FArrayPropertyInfo) == 8);

template<ELeafType Type, ELeafWidth Width>
struct TLeafArrayBinding : ILeafRangeBinding
{
	inline static constexpr SIZE_T LeafSize = SizeOf(Width);
	TLeafArrayBinding();

	virtual void SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const override;
	virtual void LoadLeaves(void* Range, FLeafRangeLoadView Leaves) const override;
	virtual bool DiffLeaves(const void* RangeA, const void* RangeB) const override;

	inline constexpr uint64 NumBytes(int32 NumItems) const
	{
		return static_cast<uint64>(NumItems) * LeafSize;
	}
};

// Reusable cache of FArrayProperty range bindings
class FArrayPropertyBindings
{
	static constexpr ESizeType SizeType = DefaultRangeMax;

	const TLeafArrayBinding<ELeafType::Bool, ELeafWidth::B8>	Bool;
	const TLeafArrayBinding<ELeafType::Float, ELeafWidth::B32>	Float;
	const TLeafArrayBinding<ELeafType::Float, ELeafWidth::B64>	Double;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B8>	IntS8;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B16>	IntS16;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B32>	IntS32;
	const TLeafArrayBinding<ELeafType::IntS, ELeafWidth::B64>	IntS64;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B8>	IntU8;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B16>	IntU16;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B32>	IntU32;
	const TLeafArrayBinding<ELeafType::IntU, ELeafWidth::B64>	IntU64;
	const FRangeBinding											Integers[2][4];

	// Cached trivial ranges shared per array shape, released when the last bound property unbinds
	TMap<FArrayPropertyInfo, FRefCountedItemRangeBinding*>	Trivials;
	// Cached large static array ranges keyed by packed (Num, Stride)
	TMap<uint64, FRefCountedItemRangeBinding*>				LargeStaticArrays;
	TMap<FBindId, FRefCountedCustomBinding*>				OverridableBindings;

	inline const ILeafRangeBinding& DownCast(const ILeafRangeBinding& In) { return In; }

	template<typename ScriptArray>
	FRefCountedItemRangeBinding*	CreateTrivial(FArrayPropertyInfo Info);
	template<typename ScriptArray>
	IItemRangeBinding*				CreateNonTrivial(FArrayPropertyInfo Info, FProperty* Inner);

	FRangeBinding					RangeBindTrivial(FArrayPropertyInfo Info, uint64 InnerCastFlags);
	FRangeBinding					RangeBindNonTrivial(FArrayPropertyInfo Info, FProperty* Inner);

	FRangeBinding 					RangeBindLargeStaticArray(uint32 Num, uint32 Stride, bool bAddSchemaRef);
	void		 					RangeUnbindLargeStaticArray(uint64 Key);

public:
	FArrayPropertyBindings()
	: Integers{{FRangeBinding(IntU8, SizeType),	FRangeBinding(IntU16, SizeType), FRangeBinding(IntU32, SizeType), FRangeBinding(IntU64, SizeType)},
			   {FRangeBinding(IntS8, SizeType),	FRangeBinding(IntS16, SizeType), FRangeBinding(IntS32, SizeType), FRangeBinding(IntS64, SizeType)}}
	{}

	~FArrayPropertyBindings();

	FRangeBinding 					RangeBind(FArrayProperty* Property);
	FDualStructId 					BindStaticArray(FMemberBinding Element, uint32 ArrayDim, uint32 ElementSize);

	void		 					RangeUnbind(FRangeMemberBinding RangeMember, FArrayProperty* Property);
	void		 					UnbindBindStaticArray(FBindId StaticArrayId, uint32 ArrayDim, uint32 ElementSize);

	FBindId 						BindOverridableArray(FArrayProperty* Property, FMemberBinding InnerBinding);
	void 							UnbindOverridableArray(FBindId Id, FArrayProperty*);

};

////////////////////////////////////////////////////////////////////////////////////////////////

class FSetBindings
{
	// Cached bindings shared per element shape, released when the last bound property unbinds
	TMap<FBindId, FRefCountedCustomBinding*>	Bindings;

	template<EPropertyKind ItemKind>
	FRefCountedCustomBinding* BindNew(FSetProperty* Property, FMemberBinding Elem, FBothStructId Both);

	FRefCountedCustomBinding* DeltaBindNew(FSetProperty* Property, FMemberBinding Elem, FBothStructId Both);

public:
	~FSetBindings();

	FBindId	Bind(FSetProperty* Property, FMemberBinding Elem);
	void	Unbind(FBindId Id, FSetProperty* Property);
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FMapBindings
{
	struct FRefCountedMap
	{
		FRefCountedCustomBinding*	Binding;
		FBindId						PairId;
		bool						bDefaultsBound;
	};

	// Cached bindings shared per key/value shape, released when the last bound property unbinds
	TMap<FBindId, FRefCountedMap>				NormalBindings;
	TMap<FBindId, FRefCountedItemRangeBinding*>	FrozenBindings;

	template<EPropertyKind KeyKind, EPropertyKind ValueKind>
	static FRefCountedItemRangeBinding* New3(FMapProperty* Property, FMapMemberBindings Members, const FBothStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom);

	template<EPropertyKind KeyKind>
	FRefCountedItemRangeBinding* New2(FMapProperty* Property, FMapMemberBindings Members, const FBothStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom);

	FRefCountedItemRangeBinding* New(FMapProperty* Property, FMapMemberBindings Members, const FBothStructId* BothMap, TConstArrayView<FInnerStruct> Inners, FRefCountedCustomBinding** OutCustom);

public:
	~FMapBindings();

	FBindId BindNormal(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members);
	FRangeBinding BindFreezable(FMapProperty* Property, FBindId PairId, FMapMemberBindings Members);

	// Returns the pair id the dropped binding referenced so the caller can release it
	FBindId UnbindNormal(FBindId CustomId);
	void UnbindFreezable(FBindId PairId);
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FPairBindings
{
	struct FRefCountedPair
	{
		int32 RefCount; // Todo: multithreading
	};

	// Cached pair schemas shared per key/value shape, released when the last bound map unbinds
	TMap<FBindId, FRefCountedPair> Bindings;

	FBindId BindImpl(FMemberBinding Key, FMemberBinding Value);

public:
	inline FMemberBinding Bind(FMemberBinding Key, FMemberBinding Value)
	{
		FMemberBinding Out(0);
		Out.InnermostId = FInnerId(BindImpl(Key, Value));
		Out.InnermostType = DefaultStructBindType;
		return Out;
	}

	void Unbind(FBindId Id);
};

////////////////////////////////////////////////////////////////////////////////////////////////

template<uint32 ItemSize>
struct TTrivialOptionalBinding : IItemRangeBinding
{
	TTrivialOptionalBinding();

	virtual void ReadItems(FSaveRangeContext& Ctx) const override;
	virtual void MakeItems(FLoadRangeContext& Ctx) const override;
};

class FOptionalBindings
{
	TTrivialOptionalBinding<1> Trivial1;
	TTrivialOptionalBinding<2> Trivial2;
	TTrivialOptionalBinding<4> Trivial4;
	TTrivialOptionalBinding<8> Trivial8;
	TTrivialOptionalBinding<12> Trivial12;
	TTrivialOptionalBinding<16> Trivial16;
	TTrivialOptionalBinding<24> Trivial24;
	TTrivialOptionalBinding<32> Trivial32;

	// Cached bindings shared per value shape, released when the last bound property unbinds
	TMap<FParameterBinding, FRefCountedItemRangeBinding*>	Bindings;

	IItemRangeBinding* BindNew(FProperty* Inner, bool& bOutAllocated);

public:
	~FOptionalBindings();

	FRangeBinding Bind(FProperty* Inner, FMemberBinding Key);
	void Unbind(FRangeMemberBinding Member, FProperty* Inner);
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FInterfaceBindings
{
	const FType ScriptInterface;
	FStructDeclarationPtr Declaration;

	// Cached bindings shared per interface class, released when the last bound property unbinds
	TMap<FBindId, FRefCountedCustomBinding*> Bindings;

public:
	FInterfaceBindings();
	~FInterfaceBindings();

	FBindId Bind(FInterfaceProperty* Property);
	void Unbind(FBindId Id);
};

////////////////////////////////////////////////////////////////////////////////////////////////

class FSparseDelegateBindings
{
	FStructDeclarationPtr Declaration;

	// Bind names are parametric over the owner, each binding lives and dies with its single owner
	TMap<FBindId, FRefCountedCustomBinding*> Bindings;

public:
	FSparseDelegateBindings();
	~FSparseDelegateBindings();

	FBindId Bind(FBindId Owner, FMulticastSparseDelegateProperty* Property);
	void Unbind(FBindId Id);
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Temporary unsafe helper for Verse::FNativeString that uses a FUtf8String wrapped in a TSharedPtr
struct FVerseStringBinding : TStringBinding<FUtf8String>
{
	using TStringBinding<FUtf8String>::TStringBinding;

	virtual void SaveLeaves(const void* Range, FLeafRangeAllocator& Out) const override;
	virtual void LoadLeaves(void* Range, FLeafRangeLoadView Items) const override;
	virtual bool DiffLeaves(const void* RangeA, const void* RangeB) const override;
};

class FStringBindings
{
	TStringBinding<FString>		TCharInstance;
	TStringBinding<FUtf8String>	Utf8Instance;
	TStringBinding<FAnsiString>	AnsiInstance;
	FVerseStringBinding			VerseInstance;
	FRangeBinding				TChar;
	FRangeBinding				Utf8;
	FRangeBinding				Ansi;
	FRangeBinding				Verse;

	const FRangeBinding& SelectBinding(uint64 CastFlags) const;

	// todo: temporary friend until function removal
	friend UE_INTERNAL UE_API const ILeafRangeBinding& GetVerseStringLeafBinding();
public:
	FStringBindings();

	FMemberBinding Bind(FProperty* Property, uint64 CastFlags) const;
};

////////////////////////////////////////////////////////////////////////////////////////////////

struct FFieldBindings
{
	~FFieldBindings() = default;

	FDualStructId Bind(const FField* Property);
	void BindFromSchema(FDualStructId Id);

private:
	FDualStructId BindEnum(FInnerPropertyId Underlying);
	FDualStructId BindArray(FInnerPropertyId Inner);
	FDualStructId BindSet(FInnerPropertyId Element);
	FDualStructId BindMap(FInnerPropertyId Key, FInnerPropertyId Value);
	FDualStructId BindOptional(FInnerPropertyId Value);

	TMap<FDualStructId, FDualStructId> EnumBindings;
	TMap<FDualStructId, FDualStructId> ArrayBindings;
	TMap<FDualStructId, FDualStructId> SetBindings;
	TMap<uint64, FDualStructId> MapBindings;
	TMap<FDualStructId, FDualStructId> OptionalBindings;
	TArray<TUniquePtr<FProperty>> DefaultProperties;
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Factory caches for reflection-driven property bindings
struct FPropertyBindingFactories
{
	// Declared first so it outlives the factories below, whose cached member bindings
	// reference cloned range arrays in this arena
	FRangeBindingAllocator	PersistentRanges;
	// Scratch for range arrays that only live for one bind batch, reset by the batch drivers
	FRangeBindingAllocator	BindScratch;

	FArrayPropertyBindings	Arrays;
	FSetBindings			Sets;
	FMapBindings			Maps;
	FPairBindings			Pairs;
	FOptionalBindings		Optionals;
	FInterfaceBindings		Interfaces;
	FSparseDelegateBindings	SparseDelegates;
	FStringBindings			Strings;
	FFieldBindings			Fields;
};

} // namespace UE::Ness

#undef UE_API
