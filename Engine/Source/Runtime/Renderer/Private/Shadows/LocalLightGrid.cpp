// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shadows/LocalLightGrid.h"

namespace UE::Shadow
{

static int32 GetCellCoordinate(double Position, double CellSize)
{
	const double Cell = FMath::FloorToDouble(Position / CellSize);
	const double Limit = double(MAX_int32 / 2);
	return int32(FMath::Clamp(Cell, -Limit, Limit));
}

static float RoundDownToFloat(double Value)
{
	// Converting rounds to nearest; stepping out by two float ulps (plus a tiny absolute margin near zero) puts the result below Value.
	const float Rounded = float(Value);
	return Rounded - (FMath::Abs(Rounded) * 2.4e-7f + 1e-6f);
}

static float RoundUpToFloat(double Value)
{
	return -RoundDownToFloat(-Value);
}

int64 FLocalLightGrid::FCellRange::Num() const
{
	// Each axis is capped so the product of three axes fits in int64; capped ranges exceed every cell limit.
	constexpr int64 MaxAxisCells = 1 << 20;
	const FIntVector Size = Max - Min + FIntVector(1);
	return FMath::Min<int64>(Size.X, MaxAxisCells) * FMath::Min<int64>(Size.Y, MaxAxisCells) * FMath::Min<int64>(Size.Z, MaxAxisCells);
}

FLocalLightGrid::FCellRange FLocalLightGrid::GetCellRange(const FBoxCenterAndExtent& Box)
{
	const FVector Center(Box.Center);
	const FVector Extent(Box.Extent);
	const FVector Min = Center - Extent;
	const FVector Max = Center + Extent;

	FCellRange Range;
	Range.Min = FIntVector(GetCellCoordinate(Min.X, CellSize), GetCellCoordinate(Min.Y, CellSize), GetCellCoordinate(Min.Z, CellSize));
	Range.Max = FIntVector(GetCellCoordinate(Max.X, CellSize), GetCellCoordinate(Max.Y, CellSize), GetCellCoordinate(Max.Z, CellSize));
	return Range;
}

void FLocalLightGrid::GetFloatBox(const FBoxCenterAndExtent& Box, FVector3f& OutMin, FVector3f& OutMax)
{
	const FVector Center(Box.Center);
	const FVector Extent(Box.Extent);
	const FVector Min = Center - Extent;
	const FVector Max = Center + Extent;
	OutMin = FVector3f(RoundDownToFloat(Min.X), RoundDownToFloat(Min.Y), RoundDownToFloat(Min.Z));
	OutMax = FVector3f(RoundUpToFloat(Max.X), RoundUpToFloat(Max.Y), RoundUpToFloat(Max.Z));
}

FLocalLightGrid::FCellLight FLocalLightGrid::MakeCellLight(const FLight& Light)
{
	FCellLight CellLight;
	GetFloatBox(Light.QueryBounds, CellLight.Min, CellLight.Max);
	CellLight.LightIndex = Light.LightIndex;
	return CellLight;
}

void FLocalLightGrid::Set(int32 LightIndex, const FSphere& Bounds, const FBox& QueryBox)
{
	while (Slots.Num() <= LightIndex)
	{
		Slots.Add(INDEX_NONE);
	}

	const FLight Light{ Bounds, FBoxCenterAndExtent(QueryBox), LightIndex };
	const FCellRange Range = GetCellRange(Light.QueryBounds);
	int32& Slot = Slots[LightIndex];
	if (Slot == INDEX_NONE)
	{
		Slot = Lights.AddDefaulted();
		Bin(Light, Range);
	}
	else
	{
		const FLight& Previous = Lights[Slot];
		const FCellRange PreviousRange = GetCellRange(Previous.QueryBounds);
		if (PreviousRange.Min != Range.Min || PreviousRange.Max != Range.Max)
		{
			Unbin(LightIndex, PreviousRange);
			Bin(Light, Range);
		}
		else
		{
			const FCellLight PreviousCellLight = MakeCellLight(Previous);
			const FCellLight CellLight = MakeCellLight(Light);
			if (PreviousCellLight.Min != CellLight.Min || PreviousCellLight.Max != CellLight.Max)
			{
				Rebox(Light, Range);
			}
		}
	}

	Lights[Slot] = Light;
}

void FLocalLightGrid::Remove(int32 LightIndex)
{
	if (!Slots.IsValidIndex(LightIndex) || Slots[LightIndex] == INDEX_NONE)
	{
		return;
	}

	const int32 Slot = Slots[LightIndex];
	Unbin(LightIndex, GetCellRange(Lights[Slot].QueryBounds));
	Slots[LightIndex] = INDEX_NONE;
	Lights.RemoveAtSwap(Slot, EAllowShrinking::No);
	if (Lights.IsValidIndex(Slot))
	{
		Slots[Lights[Slot].LightIndex] = Slot;
	}
}

const FLocalLightGrid::FLight* FLocalLightGrid::Find(int32 LightIndex) const
{
	if (!Slots.IsValidIndex(LightIndex) || Slots[LightIndex] == INDEX_NONE)
	{
		return nullptr;
	}

	return &Lights[Slots[LightIndex]];
}

void FLocalLightGrid::ApplyWorldOffset(const FVector& Offset)
{
	Cells.Reset();
	LargeLights.Reset();
	for (FLight& Light : Lights)
	{
		Light.Bounds.Center += Offset;
		Light.QueryBounds.Center += FVector4(Offset, 0.0);
		Bin(Light, GetCellRange(Light.QueryBounds));
	}
}

SIZE_T FLocalLightGrid::GetAllocatedSize() const
{
	SIZE_T Size = Lights.GetAllocatedSize() + Slots.GetAllocatedSize() + Cells.GetAllocatedSize() + LargeLights.GetAllocatedSize();
	for (const TPair<FIntVector, FCellLights>& Cell : Cells)
	{
		Size += Cell.Value.GetAllocatedSize();
	}

	return Size;
}

void FLocalLightGrid::Bin(const FLight& Light, const FCellRange& Range)
{
	if (Range.Num() > MaxCellsPerLight)
	{
		LargeLights.Add(Light.LightIndex);
		return;
	}

	const FCellLight CellLight = MakeCellLight(Light);
	ForEachCell(Range, [this, &CellLight](const FIntVector& Cell)
	{
		Cells.FindOrAdd(Cell).Add(CellLight);
	});
}

void FLocalLightGrid::Rebox(const FLight& Light, const FCellRange& Range)
{
	if (Range.Num() > MaxCellsPerLight)
	{
		return;
	}

	const FCellLight CellLight = MakeCellLight(Light);
	ForEachCell(Range, [this, &CellLight](const FIntVector& Cell)
	{
		FCellLights& CellLights = Cells.FindChecked(Cell);
		FCellLight* Listed = CellLights.FindByPredicate([&CellLight](const FCellLight& Other) { return Other.LightIndex == CellLight.LightIndex; });
		check(Listed);
		*Listed = CellLight;
	});
}

void FLocalLightGrid::Unbin(int32 LightIndex, const FCellRange& Range)
{
	if (Range.Num() > MaxCellsPerLight)
	{
		LargeLights.RemoveSingleSwap(LightIndex, EAllowShrinking::No);
		return;
	}

	ForEachCell(Range, [this, LightIndex](const FIntVector& Cell)
	{
		FCellLights& CellLights = Cells.FindChecked(Cell);
		const int32 Listed = CellLights.IndexOfByPredicate([LightIndex](const FCellLight& CellLight) { return CellLight.LightIndex == LightIndex; });
		check(Listed != INDEX_NONE);
		CellLights.RemoveAtSwap(Listed, EAllowShrinking::No);
		if (CellLights.IsEmpty())
		{
			Cells.Remove(Cell);
		}
	});
}

FString FLocalLightGrid::CheckIntegrity() const
{
	for (int32 Slot = 0; Slot < Lights.Num(); ++Slot)
	{
		const int32 LightIndex = Lights[Slot].LightIndex;
		if (!Slots.IsValidIndex(LightIndex) || Slots[LightIndex] != Slot)
		{
			return FString::Printf(TEXT("light %d at position %d is not found by its index"), LightIndex, Slot);
		}
	}

	int64 NumExpectedCellEntries = 0;
	int32 NumExpectedLargeLights = 0;
	for (const FLight& Light : Lights)
	{
		const FCellRange Range = GetCellRange(Light.QueryBounds);
		if (Range.Num() > MaxCellsPerLight)
		{
			++NumExpectedLargeLights;
			if (!LargeLights.Contains(Light.LightIndex))
			{
				return FString::Printf(TEXT("large light %d is not in the large light list"), Light.LightIndex);
			}

			continue;
		}

		NumExpectedCellEntries += Range.Num();
		const FCellLight Expected = MakeCellLight(Light);
		bool bListedEverywhere = true;
		bool bBoxesCurrent = true;
		ForEachCell(Range, [this, &Expected, &bListedEverywhere, &bBoxesCurrent](const FIntVector& Cell)
		{
			const FCellLights* CellLights = Cells.Find(Cell);
			const FCellLight* Listed = CellLights ? CellLights->FindByPredicate([&Expected](const FCellLight& CellLight) { return CellLight.LightIndex == Expected.LightIndex; }) : nullptr;
			bListedEverywhere &= Listed != nullptr;
			bBoxesCurrent &= !Listed || (Listed->Min == Expected.Min && Listed->Max == Expected.Max);
		});

		if (!bListedEverywhere)
		{
			return FString::Printf(TEXT("light %d is missing from a cell of its query box"), Light.LightIndex);
		}

		if (!bBoxesCurrent)
		{
			return FString::Printf(TEXT("light %d has a stale box in a cell"), Light.LightIndex);
		}
	}

	int64 NumCellEntries = 0;
	for (const TPair<FIntVector, FCellLights>& Cell : Cells)
	{
		NumCellEntries += Cell.Value.Num();
	}

	if (NumCellEntries != NumExpectedCellEntries || LargeLights.Num() != NumExpectedLargeLights)
	{
		return FString::Printf(TEXT("grid lists %lld cell entries and %d large lights, expected %lld and %d"), NumCellEntries, LargeLights.Num(), NumExpectedCellEntries, NumExpectedLargeLights);
	}

	return FString();
}

}
