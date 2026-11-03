// Copyright Epic Games, Inc. All Rights Reserved.

#include "Primitives/DoodleBrushStyle.h"

namespace UE::Doodle
{

void FDoodleBrushStyles::AddStyle(const FBrushStyle& InStyle)
{
	BrushSizes.Add(InStyle.Size);
	BrushColors.Add(InStyle.Color);
}

void FDoodleBrushStyles::ReserveStyles(int32 InNum)
{
	BrushSizes.Reserve(InNum);
	BrushColors.Reserve(InNum);
}

void FDoodleBrushStyles::AppendStyles(FDoodleBrushStyles&& InOther)
{
	BrushSizes.Append(MoveTemp(InOther.BrushSizes));
	BrushColors.Append(MoveTemp(InOther.BrushColors));
}

void FDoodleBrushStyles::RemoveStyleSwap(int32 InIndex, EAllowShrinking InAllowShrinking)
{
	BrushSizes.RemoveAtSwap(InIndex, InAllowShrinking);
	BrushColors.RemoveAtSwap(InIndex, InAllowShrinking);
}

void FDoodleBrushStyles::RemoveStyle(int32 InIndex, EAllowShrinking InAllowShrinking)
{
	BrushSizes.RemoveAt(InIndex, InAllowShrinking);
	BrushColors.RemoveAt(InIndex, InAllowShrinking);
}

void FDoodleBrushStyles::ShrinkStyles()
{
	BrushSizes.Shrink();
	BrushColors.Shrink();
}

void FDoodleBrushStyles::EmptyStyles()
{
	BrushSizes.Empty();
	BrushColors.Empty();
}

SIZE_T FDoodleBrushStyles::GetStylesAllocatedSize() const
{
	return BrushSizes.GetAllocatedSize() + BrushColors.GetAllocatedSize();
}

} // UE::Doodle
