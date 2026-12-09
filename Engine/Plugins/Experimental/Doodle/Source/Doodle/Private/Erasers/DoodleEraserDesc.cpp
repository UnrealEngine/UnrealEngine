// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Erasers/DoodleEraserDesc.h"
#include "DoodleUtils.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Doodle
{

bool FEraserTip::IsHard() const
{
	return Opacity >= 1.f && Hardness >= 1.f;
}

float FEraserTip::GetFullEraseScale() const
{
	return Opacity >= 1.f ? Hardness : -1.f;
}

float FEraserStyle::GetBoxFadeDepth() const
{
	// It is as wide as the fade at the edge of a path
	return FMath::Max(Size, 0.f) * 0.5f * (1.f - FMath::Clamp(Tip.Hardness, 0.f, 1.f));
}

FEraserStyle FDoodleEraserDescs::GetStyle(int32 InIndex) const
{
	return FEraserStyle
		{
			.Size = BrushSizes[InIndex],
			.Tip = FEraserTip
				{
					.Opacity = Opacities[InIndex],
					.Hardness = Hardnesses[InIndex],
				},
		};
}

void FDoodleEraserDescs::AddDesc(const FGuid& InId, const FEraserStyle& InStyle)
{
	Ids.Add(InId);
	BrushSizes.Add(InStyle.Size);
	Opacities.Add(FMath::Clamp(InStyle.Tip.Opacity, 0.f, 1.f));
	Hardnesses.Add(FMath::Clamp(InStyle.Tip.Hardness, 0.f, 1.f));
}

void FDoodleEraserDescs::ReserveDescs(int32 InNum)
{
	Ids.Reserve(InNum);
	BrushSizes.Reserve(InNum);
	Opacities.Reserve(InNum);
	Hardnesses.Reserve(InNum);
}

void FDoodleEraserDescs::AppendDescs(FDoodleEraserDescs&& InOther)
{
	Ids.Append(MoveTemp(InOther.Ids));
	BrushSizes.Append(MoveTemp(InOther.BrushSizes));
	Opacities.Append(MoveTemp(InOther.Opacities));
	Hardnesses.Append(MoveTemp(InOther.Hardnesses));
}

void FDoodleEraserDescs::RemoveDescs(TConstArrayView<int32> InSortedIndices)
{
	RemoveGroupsSafe(Ids, 1, InSortedIndices);
	RemoveGroupsSafe(BrushSizes, 1, InSortedIndices);
	RemoveGroupsSafe(Opacities, 1, InSortedIndices);
	RemoveGroupsSafe(Hardnesses, 1, InSortedIndices);
}

void FDoodleEraserDescs::ShrinkDescs()
{
	Ids.Shrink();
	BrushSizes.Shrink();
	Opacities.Shrink();
	Hardnesses.Shrink();
}

void FDoodleEraserDescs::EmptyDescs()
{
	Ids.Empty();
	BrushSizes.Empty();
	Opacities.Empty();
	Hardnesses.Empty();
}

SIZE_T FDoodleEraserDescs::GetDescsAllocatedSize() const
{
	return Ids.GetAllocatedSize()
		+ BrushSizes.GetAllocatedSize()
		+ Opacities.GetAllocatedSize()
		+ Hardnesses.GetAllocatedSize();
}

void FDoodleEraserDescs::ResetDescs(TArray<FGuid>&& InIds, TArray<float>&& InBrushSizes, TArray<float>&& InOpacities, TArray<float>&& InHardnesses)
{
	Ids = MoveTemp(InIds);
	BrushSizes = MoveTemp(InBrushSizes);
	Opacities = MoveTemp(InOpacities);
	Hardnesses = MoveTemp(InHardnesses);

	if (Opacities.Num() != Num())
	{
		Opacities.Init(1.f, Num());
	}
	if (Hardnesses.Num() != Num())
	{
		Hardnesses.Init(1.f, Num());
	}
}

bool FDoodleEraserDescs::HasValidNum() const
{
	return Num() == BrushSizes.Num()
		&& Num() == Opacities.Num()
		&& Num() == Hardnesses.Num();
}

} // UE::Doodle
