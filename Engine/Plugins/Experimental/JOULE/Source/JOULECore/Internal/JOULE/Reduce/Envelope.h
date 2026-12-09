// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace JOULE
{
	inline constexpr int32  GCellKeyBits           = 21;
	inline constexpr int64  GCellKeyBias           = 1 << 20;
	inline constexpr double GEnvelopeCellEdgeScale = 1.5;
	inline constexpr size_t GBucketSortParallelMin = 1u << 16;
	inline constexpr int32  GBucketSortNumBuckets  = 256;
	inline constexpr double GEnvelopeBoxSlack      = 1e-9;

	struct FCellItem
	{
		uint64 Cell = 0;
		int32  Item = 0;

		bool operator<(const FCellItem& Rhs) const
		{
			return Cell < Rhs.Cell || (!(Rhs.Cell < Cell) && Item < Rhs.Item);
		}
	};

	template <typename T, typename FBucketOf>
	static void SortBucketed(std::vector<T>& Items, const FBucketOf& BucketOf)
	{
		if (Items.size() < GBucketSortParallelMin)
		{
			std::sort(Items.begin(), Items.end());
			return;
		}

		std::array<size_t, GBucketSortNumBuckets + 1> Start{};
		for (const T& Item : Items)
		{
			Start[BucketOf(Item) + 1]++;
		}

		for (int32 Bucket = 0; Bucket < GBucketSortNumBuckets; Bucket++)
		{
			Start[Bucket + 1] += Start[Bucket];
		}

		std::vector<T> Scattered(Items.size());
		{
			std::array<size_t, GBucketSortNumBuckets> Cursor{};
			for (int32 Bucket = 0; Bucket < GBucketSortNumBuckets; Bucket++)
			{
				Cursor[Bucket] = Start[Bucket];
			}

			for (const T& Item : Items)
			{
				Scattered[Cursor[BucketOf(Item)]++] = Item;
			}
		}

		Items.swap(Scattered);

		ParallelFor(GBucketSortNumBuckets, [&Items, &Start](int32 Bucket)
		{
			std::sort(Items.begin() + Start[Bucket], Items.begin() + Start[Bucket + 1]);
		});
	}

	static int32 EdgeKeyBucket(uint64 Key, int32 NumVerts)
	{
		const uint64 Bucket = (Key >> 32) * static_cast<uint64>(GBucketSortNumBuckets) / static_cast<uint64>(std::max(NumVerts, 1));

		return static_cast<int32>(std::min<uint64>(Bucket, GBucketSortNumBuckets - 1));
	}

	inline uint64 Mix64(uint64 Z)
	{
		Z += 0x9E3779B97F4A7C15ull;
		Z = (Z ^ (Z >> 30)) * 0xBF58476D1CE4E5B9ull;
		Z = (Z ^ (Z >> 27)) * 0x94D049BB133111EBull;
		return Z ^ (Z >> 31);
	}

	struct FLinearMap
	{
		std::vector<uint64> Keys;
		std::vector<int32> Vals;
		uint64 Mask = 0;

		void Init(size_t Cap)
		{
			size_t Size = 16;
			while (Size < Cap * 2)
			{
				Size <<= 1;
			}

			Keys.assign(Size, ~0ull);
			Vals.assign(Size, -1);
			Mask = Size - 1;
		}

		uint64 Slot(uint64 Key) const
		{
			uint64 Idx = Mix64(Key) & Mask;
			while (Keys[Idx] != Key && Keys[Idx] != ~0ull)
			{
				Idx = (Idx + 1) & Mask;
			}
			return Idx;
		}

		int32 Get(uint64 Key) const
		{
			const uint64 Idx = Slot(Key);
			return Keys[Idx] == Key ? Vals[Idx] : -1;
		}

		void Set(uint64 Key, int32 Value)
		{
			const uint64 Idx = Slot(Key);
			Keys[Idx] = Key;
			Vals[Idx] = Value;
		}
	};

	inline double DistPointTri(const Vec3& Point, const Vec3& A, const Vec3& B, const Vec3& C)
	{
		const Vec3 Ab = B - A, Ac = C - A, Ap = Point - A;
		const double d1 = Ab.dot(Ap), d2 = Ac.dot(Ap);
		if (d1 <= 0.0 && d2 <= 0.0)
		{
			return Ap.norm();
		}

		const Vec3 Bp = Point - B;
		const double d3 = Ab.dot(Bp), d4 = Ac.dot(Bp);
		if (d3 >= 0.0 && d4 <= d3)
		{
			return Bp.norm();
		}

		const double Vc = d1 * d4 - d3 * d2;
		if (Vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
		{
			return (Ap - Ab * (d1 / (d1 - d3))).norm();
		}

		const Vec3 Cp = Point - C;
		const double d5 = Ab.dot(Cp), d6 = Ac.dot(Cp);
		if (d6 >= 0.0 && d5 <= d6)
		{
			return Cp.norm();
		}

		const double Vb = d5 * d2 - d1 * d6;
		if (Vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
		{
			return (Ap - Ac * (d2 / (d2 - d6))).norm();
		}

		const double Va = d3 * d6 - d5 * d4;
		if (Va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0)
		{
			return (Bp - (C - B) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)))).norm();
		}

		const double Den = 1.0 / (Va + Vb + Vc);
		return (Ap - (Ab * (Vb * Den) + Ac * (Vc * Den))).norm();
	}

	inline bool OutsideBox(const Vec3& Point, const Vec3& Lo, const Vec3& Hi, double Pad)
	{
		return Point.x() < Lo.x() - Pad || Point.y() < Lo.y() - Pad || Point.z() < Lo.z() - Pad
			|| Point.x() > Hi.x() + Pad || Point.y() > Hi.y() + Pad || Point.z() > Hi.z() + Pad;
	}

	struct FEnvelopeGrid
	{
		static uint64 CellKey(int64 Ix, int64 Iy, int64 Iz)
		{
			return (uint64)(Ix + GCellKeyBias) | ((uint64)(Iy + GCellKeyBias) << GCellKeyBits)
				| ((uint64)(Iz + GCellKeyBias) << (2 * GCellKeyBits));
		}
	};
}
