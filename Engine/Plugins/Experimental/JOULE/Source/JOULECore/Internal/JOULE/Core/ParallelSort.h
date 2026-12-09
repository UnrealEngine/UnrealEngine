// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/ParallelFor.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace JOULE
{
	inline constexpr size_t GParallelSortMinItems = 65536;
	inline constexpr int32 GParallelSortBuckets = 64;
	inline constexpr int32 GParallelSortOversample = 16;

	template <typename T>
	int32 ParallelSortBucketOf(const std::vector<T>& Splitters, const T& Item)
	{
		return static_cast<int32>(std::upper_bound(Splitters.begin(), Splitters.end(), Item) - Splitters.begin());
	}

	inline size_t ParallelSortStripeEdge(size_t NumItems, int32 Stripe, int32 Stripes)
	{
		return NumItems * Stripe / Stripes;
	}

	/** Same result as std::sort, ties in no particular order */
	template <typename T>
	void ParallelSort(std::vector<T>& Items)
	{
		const size_t NumItems = Items.size();
		if (NumItems < GParallelSortMinItems)
		{
			std::sort(Items.begin(), Items.end());
			return;
		}

		// Splitters from an evenly spaced sample
		std::vector<T> Sample;
		Sample.reserve(GParallelSortBuckets * GParallelSortOversample);
		for (int32 i = 0; i < GParallelSortBuckets * GParallelSortOversample; ++i)
		{
			Sample.push_back(Items[NumItems * i / (GParallelSortBuckets * GParallelSortOversample)]);
		}

		std::sort(Sample.begin(), Sample.end());

		std::vector<T> Splitters;
		for (int32 Bucket = 1; Bucket < GParallelSortBuckets; ++Bucket)
		{
			Splitters.push_back(Sample[Bucket * GParallelSortOversample]);
		}

		// Count per stripe and bucket, then scatter every stripe into its slots
		const int32 Stripes = GParallelSortBuckets;
		std::vector<size_t> Count(static_cast<size_t>(Stripes) * GParallelSortBuckets, 0);
		ParallelFor(Stripes, [&](int32 Stripe)
		{
			const size_t Begin = ParallelSortStripeEdge(NumItems, Stripe, Stripes);
			const size_t End = ParallelSortStripeEdge(NumItems, Stripe + 1, Stripes);
			for (size_t i = Begin; i < End; ++i)
			{
				++Count[static_cast<size_t>(Stripe) * GParallelSortBuckets + ParallelSortBucketOf(Splitters, Items[i])];
			}
		});

		std::vector<size_t> Offset(Count.size(), 0);
		std::vector<size_t> BucketStart(GParallelSortBuckets + 1, 0);
		size_t Running = 0;
		for (int32 Bucket = 0; Bucket < GParallelSortBuckets; ++Bucket)
		{
			BucketStart[Bucket] = Running;
			for (int32 Stripe = 0; Stripe < Stripes; ++Stripe)
			{
				Offset[static_cast<size_t>(Stripe) * GParallelSortBuckets + Bucket] = Running;
				Running += Count[static_cast<size_t>(Stripe) * GParallelSortBuckets + Bucket];
			}
		}

		BucketStart[GParallelSortBuckets] = Running;

		std::vector<T> Scattered(NumItems);
		ParallelFor(Stripes, [&](int32 Stripe)
		{
			size_t* Cursor = &Offset[static_cast<size_t>(Stripe) * GParallelSortBuckets];
			const size_t Begin = ParallelSortStripeEdge(NumItems, Stripe, Stripes);
			const size_t End = ParallelSortStripeEdge(NumItems, Stripe + 1, Stripes);
			for (size_t i = Begin; i < End; ++i)
			{
				Scattered[Cursor[ParallelSortBucketOf(Splitters, Items[i])]++] = Items[i];
			}
		});

		ParallelFor(GParallelSortBuckets, [&](int32 Bucket)
		{
			std::sort(Scattered.begin() + BucketStart[Bucket], Scattered.begin() + BucketStart[Bucket + 1]);
		});

		Items.swap(Scattered);
	}
}
