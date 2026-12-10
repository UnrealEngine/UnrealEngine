// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/UniquePtr.h"
#include "NessBindContainerHelper.h"

class FArrayProperty;
class FProperty;

namespace Ness::UE
{


////////////////////////////////////////////////////////////////////////////////////////////////

// Helps cache array property range bindings
struct FArrayPropertyInfo
{
	explicit FArrayPropertyInfo(FArrayProperty* Property);

	union
	{
		struct
		{
			uint32	bDestructor : 1;
			uint32	bConstructor : 1;
			uint32	ItemAlign : 30;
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

// Reusable cache of FArrayProperty simple range bindings. 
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
	TMap<FArrayPropertyInfo, TUniquePtr<FRefCountedItemRangeBinding>>	Trivials;
	// Cached large static array ranges keyed by packed (Num, Stride)
	TMap<uint64, TUniquePtr<FRefCountedItemRangeBinding>>				LargeStaticArrays;

	inline const ILeafRangeBinding& DownCast(const ILeafRangeBinding& In) { return In; }

	FRefCountedItemRangeBinding*	CreateTrivial(FArrayPropertyInfo Info);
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
	void		 					UnbindStaticArray(FBindId StaticArrayId, uint32 ArrayDim, uint32 ElementSize);
};

} // namespace Ness::UE
