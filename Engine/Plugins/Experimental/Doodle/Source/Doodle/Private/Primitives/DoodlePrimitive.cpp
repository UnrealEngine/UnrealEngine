// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodlePrimitive.h"

namespace UE::Doodle
{

void FDoodlePrimitiveDescs::AddDesc(const FPrimitiveDesc& InDesc)
{
	PrimitiveIds.Add(FGuid::NewGuid());
	DrawOrders.Add(InDesc.DrawOrder);
}

void FDoodlePrimitiveDescs::ReserveDescs(int32 InNum)
{
	PrimitiveIds.Reserve(InNum);
	DrawOrders.Reserve(InNum);
}

void FDoodlePrimitiveDescs::AppendDescs(FDoodlePrimitiveDescs&& InOther)
{
	PrimitiveIds.Append(MoveTemp(InOther.PrimitiveIds));
	DrawOrders.Append(MoveTemp(InOther.DrawOrders));
}

void FDoodlePrimitiveDescs::RemoveDescSwap(int32 InIndex, EAllowShrinking InAllowShrinking)
{
	PrimitiveIds.RemoveAtSwap(InIndex, InAllowShrinking);
	DrawOrders.RemoveAtSwap(InIndex, InAllowShrinking);
}

void FDoodlePrimitiveDescs::RemoveDesc(int32 InIndex, EAllowShrinking InAllowShrinking)
{
	PrimitiveIds.RemoveAt(InIndex, InAllowShrinking);
	DrawOrders.RemoveAt(InIndex, InAllowShrinking);
}

void FDoodlePrimitiveDescs::ShrinkDescs()
{
	PrimitiveIds.Shrink();
	DrawOrders.Shrink();
}

void FDoodlePrimitiveDescs::EmptyDescs()
{
	PrimitiveIds.Empty();
	DrawOrders.Empty();
}

SIZE_T FDoodlePrimitiveDescs::GetDescsAllocatedSize() const
{
	return PrimitiveIds.GetAllocatedSize()
		+ DrawOrders.GetAllocatedSize();
}

} // UE::Doodle
