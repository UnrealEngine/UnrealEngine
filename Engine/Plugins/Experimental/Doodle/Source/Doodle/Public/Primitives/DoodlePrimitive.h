// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "DoodlePrimitive.generated.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FPrimitiveDesc
{
	uint32 DrawOrder = 0;
};

/** Base struct for all doodle primitives */
USTRUCT()
struct FDoodlePrimitiveDescs
{
	GENERATED_BODY()

	int32 Num() const
	{
		return DrawOrders.Num();
	}

	TConstArrayView<FGuid> GetPrimitiveIds() const
	{
		return PrimitiveIds;
	}
	TArrayView<FGuid> GetPrimitiveIds()
	{
		return PrimitiveIds;
	}

	TConstArrayView<uint32> GetDrawOrders() const
	{
		return DrawOrders;
	}
	TArrayView<uint32> GetDrawOrders()
	{
		return DrawOrders;
	}

private:
	/** Adds a new primitive */
	UE_API void AddDesc(const FPrimitiveDesc& InDesc);

	/** Reserve a new number of primitives. Behaves in the same way reserving containers do */
	UE_API void ReserveDescs(int32 InNum);

	/** Appends other primitive descs to this */
	UE_API void AppendDescs(FDoodlePrimitiveDescs&& InOther);

	/** Removes the desc at the given index, swapping in the last element. The index must be valid. Does not preserve order. */
	UE_API void RemoveDescSwap(int32 InIndex, EAllowShrinking InAllowShrinking);

	/** Removes the desc at the given index, preserving the order of the remaining elements. The index must be valid. */
	UE_API void RemoveDesc(int32 InIndex, EAllowShrinking InAllowShrinking);

	/** Shrinks the arrays in this structure */
	UE_API void ShrinkDescs();

	/** Empties the arrays in this struct */
	UE_API void EmptyDescs();

	/** Returns the number of bytes allocated by the arrays in this struct */
	UE_API SIZE_T GetDescsAllocatedSize() const;

	/** Unique identifiers for the primitives */
	UPROPERTY()
	TArray<FGuid> PrimitiveIds;

	/** Describes the draw order of the primitives */
	UPROPERTY()
	TArray<uint32> DrawOrders;

	template<typename InPrimitive>
	friend struct TPrimitiveDescsProvider;
};

/** Provides array view getters for all the properties of the primitive desc, and protected functions for safely manipulating the arrays in the FDoodlePrimitiveDescs struct  */
template<typename InPrimitive>
struct TPrimitiveDescsProvider
{
	const FDoodlePrimitiveDescs& GetDescs() const
	{
		return static_cast<const InPrimitive*>(this)->Descs;
	}
	FDoodlePrimitiveDescs& GetDescsMutable()
	{
		return static_cast<InPrimitive*>(this)->Descs;
	}

	TConstArrayView<FGuid> GetPrimitiveIds() const
	{
		return GetDescs().GetPrimitiveIds();
	}
	TArrayView<FGuid> GetPrimitiveIds()
	{
		return GetDescsMutable().GetPrimitiveIds();
	}

	TConstArrayView<uint32> GetDrawOrders() const
	{
		return GetDescs().GetDrawOrders();
	}
	TArrayView<uint32> GetDrawOrders()
	{
		return GetDescsMutable().GetDrawOrders();
	}

protected:
	void AddDesc(const FPrimitiveDesc& InDesc)
	{
		GetDescsMutable().AddDesc(InDesc);
	}

	void ReserveDescs(int32 InNum)
	{
		GetDescsMutable().ReserveDescs(InNum);
	}

	void AppendDescs(FDoodlePrimitiveDescs&& InOther)
	{
		GetDescsMutable().AppendDescs(MoveTemp(InOther));
	}

	void RemoveDescSwap(int32 InIndex, EAllowShrinking InAllowShrinking)
	{
		GetDescsMutable().RemoveDescSwap(InIndex, InAllowShrinking);
	}

	void RemoveDesc(int32 InIndex, EAllowShrinking InAllowShrinking)
	{
		GetDescsMutable().RemoveDesc(InIndex, InAllowShrinking);
	}

	void ShrinkDescs()
	{
		GetDescsMutable().ShrinkDescs();
	}

	void EmptyDescs()
	{
		GetDescsMutable().EmptyDescs();
	}

	SIZE_T GetDescsAllocatedSize() const
	{
		return GetDescs().GetDescsAllocatedSize();
	}
};

} // UE::Doodle

#undef UE_API
