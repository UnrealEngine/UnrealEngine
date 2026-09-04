// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <array>
#include <vector>

namespace JOULE
{
	inline constexpr int32  GCellKeyBits           = 21;
	inline constexpr int64  GCellKeyBias           = 1 << 20;
	inline constexpr double GEnvelopeLevel1Scale   = 16.0;
	inline constexpr double GEnvelopeCellEdgeScale = 1.5;
	inline constexpr int64  GMaxCellSpan           = 64;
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

	static void SortCellItems(std::vector<FCellItem>& Items)
	{
		uint64 ZLo = ~0ull;
		uint64 ZHi = 0;
		for (const FCellItem& Item : Items)
		{
			ZLo = std::min(ZLo, Item.Cell >> (2 * GCellKeyBits));
			ZHi = std::max(ZHi, Item.Cell >> (2 * GCellKeyBits));
		}

		const uint64 ZSpan = Items.empty() ? 1 : ZHi - ZLo + 1;
		SortBucketed(Items, [ZLo, ZSpan](const FCellItem& Item)
		{
			return static_cast<int32>(((Item.Cell >> (2 * GCellKeyBits)) - ZLo) * static_cast<uint64>(GBucketSortNumBuckets) / ZSpan);
		});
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

		int32 Bump(uint64 Key, int32 Delta)
		{
			const uint64 Idx = Slot(Key);
			const int32 Value = (Keys[Idx] == Key && Vals[Idx] > 0 ? Vals[Idx] : 0) + Delta;
			Keys[Idx] = Key;
			Vals[Idx] = Value;
			return Value;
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

		void Build(const std::vector<Vec3>& Verts, const std::vector<int32>& TriIdx, const Vec3& BLo, double Cell0)
		{
			VP = &Verts;
			TP = &TriIdx;
			C0 = Cell0;
			C1 = Cell0 * GEnvelopeLevel1Scale;
			Lo = BLo - Vec3(C0, C0, C0);
			const size_t NumTris = TriIdx.size() / 3;
			std::vector<FCellItem> Ins0, Ins1;
			Ins0.reserve(NumTris * 2);
			BoxLo.resize(NumTris);
			BoxHi.resize(NumTris);

			for (size_t Tri = 0; Tri < NumTris; Tri++)
			{
				const Vec3 A = Verts[TriIdx[3 * Tri]], B = Verts[TriIdx[3 * Tri + 1]], C = Verts[TriIdx[3 * Tri + 2]];
				const Vec3 TriLo = A.cwiseMin(B).cwiseMin(C);
				const Vec3 TriHi = A.cwiseMax(B).cwiseMax(C);
				BoxLo[Tri] = TriLo;
				BoxHi[Tri] = TriHi;

				for (int32 Level = 0; Level < 2; Level++)
				{
					const double Cell = Level ? C1 : C0;
					const int64 x0 = (int64)std::floor((TriLo.x() - Lo.x()) / Cell);
					const int64 x1 = (int64)std::floor((TriHi.x() - Lo.x()) / Cell);
					const int64 y0 = (int64)std::floor((TriLo.y() - Lo.y()) / Cell);
					const int64 y1 = (int64)std::floor((TriHi.y() - Lo.y()) / Cell);
					const int64 z0 = (int64)std::floor((TriLo.z() - Lo.z()) / Cell);
					const int64 z1 = (int64)std::floor((TriHi.z() - Lo.z()) / Cell);

					if ((x1 - x0 + 1) * (y1 - y0 + 1) * (z1 - z0 + 1) > GMaxCellSpan)
					{
						if (Level == 1)
						{
							Always.push_back((int32)Tri);
						}
						continue;
					}

					std::vector<FCellItem>& Ins = Level ? Ins1 : Ins0;
					for (int64 z = z0; z <= z1; z++)
					{
						for (int64 y = y0; y <= y1; y++)
						{
							for (int64 x = x0; x <= x1; x++)
							{
								Ins.push_back({CellKey(x, y, z), (int32)Tri});
							}
						}
					}

					break;
				}
			}

			const auto Finish = [](std::vector<FCellItem>& Ins, FLinearMap& Start,
				std::vector<uint64>& CellKeys, std::vector<int32>& Items)
			{
				SortCellItems(Ins);
				CellKeys.resize(Ins.size());
				Items.resize(Ins.size());

				for (size_t i = 0; i < Ins.size(); i++)
				{
					CellKeys[i] = Ins[i].Cell;
					Items[i] = Ins[i].Item;
				}

				size_t NumOccupied = 0;
				for (size_t i = 0; i < CellKeys.size(); i++)
				{
					if (!i || CellKeys[i] != CellKeys[i - 1])
					{
						NumOccupied++;
					}
				}

				Start.Init(NumOccupied + 8);
				for (size_t i = 0; i < CellKeys.size(); i++)
				{
					if (!i || CellKeys[i] != CellKeys[i - 1])
					{
						Start.Set(CellKeys[i], (int32)i);
					}
				}

				Ins.clear();
				Ins.shrink_to_fit();
			};

			Finish(Ins0, Start0, Key0, It0);
			Finish(Ins1, Start1, Key1, It1);
		}

		bool Within(const Vec3& Point, double Eps, int32& LastHit) const
		{
			const std::vector<Vec3>& Verts = *VP;
			const std::vector<int32>& TriIdx = *TP;
			const double Pad = Eps * (1.0 + GEnvelopeBoxSlack);

			const auto Hit = [&Point, &Verts, &TriIdx, Eps, Pad, this](int32 Tri)
			{
				return !OutsideBox(Point, BoxLo[Tri], BoxHi[Tri], Pad)
					&& DistPointTri(Point, Verts[TriIdx[3 * Tri]], Verts[TriIdx[3 * Tri + 1]], Verts[TriIdx[3 * Tri + 2]]) <= Eps;
			};

			if (LastHit >= 0 && Hit(LastHit))
			{
				return true;
			}

			for (int32 Tri : Always)
			{
				if (Hit(Tri))
				{
					LastHit = Tri;
					return true;
				}
			}

			for (int32 Level = 0; Level < 2; Level++)
			{
				const std::vector<uint64>& CellKeys = Level ? Key1 : Key0;
				if (CellKeys.empty())
				{
					continue;
				}

				const double Cell = Level ? C1 : C0;
				const FLinearMap& Start = Level ? Start1 : Start0;
				const std::vector<int32>& Items = Level ? It1 : It0;

				const int64 x0 = (int64)std::floor((Point.x() - Eps - Lo.x()) / Cell);
				const int64 x1 = (int64)std::floor((Point.x() + Eps - Lo.x()) / Cell);
				const int64 y0 = (int64)std::floor((Point.y() - Eps - Lo.y()) / Cell);
				const int64 y1 = (int64)std::floor((Point.y() + Eps - Lo.y()) / Cell);
				const int64 z0 = (int64)std::floor((Point.z() - Eps - Lo.z()) / Cell);
				const int64 z1 = (int64)std::floor((Point.z() + Eps - Lo.z()) / Cell);

				for (int64 z = z0; z <= z1; z++)
				{
					for (int64 y = y0; y <= y1; y++)
					{
						for (int64 x = x0; x <= x1; x++)
						{
							const uint64 Key = CellKey(x, y, z);
							const int32 First = Start.Get(Key);
							if (First < 0)
							{
								continue;
							}

							for (size_t i = (size_t)First; i < CellKeys.size() && CellKeys[i] == Key; i++)
							{
								const int32 Tri = Items[i];
								if (Hit(Tri))
								{
									LastHit = Tri;
									return true;
								}
							}
						}
					}
				}
			}

			return false;
		}
		
		Vec3 Lo = Vec3::Zero();
		double C0 = 1.0, C1 = 1.0;
		FLinearMap Start0, Start1;
		std::vector<uint64> Key0, Key1;
		std::vector<int32> It0, It1, Always;
		const std::vector<Vec3>* VP = nullptr;
		const std::vector<int32>* TP = nullptr;

		/** Per-triangle bounding box, the pre-reject of Within */
		std::vector<Vec3> BoxLo, BoxHi;
	};
}
