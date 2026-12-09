// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "HAL/UnrealMemory.h"

#include <algorithm>
#include <cstdint>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

// Independent of JNI and RHI.
namespace ElectraCpuYuvCopy
{
	struct FSource
	{
		const uint8_t* Data = nullptr;
		uint64_t Size = 0;
		uint32_t Pitch = 0;
		uint32_t PixelStride = 0;
		uint32_t Width = 0;
		uint32_t Height = 0;
	};

	struct FDestination
	{
		uint8_t* Data = nullptr;
		uint64_t Size = 0;
		uint32_t Pitch = 0;
	};

	inline bool MakeSource(FSource& Out, const uint8_t* Base, int64_t Capacity, int32_t Position,
		int32_t Remaining, int32_t Pitch, int32_t PixelStride, int32_t X, int32_t Y, int32_t Width, int32_t Height)
	{
		if (!Base || Capacity < 0 || Position < 0 || Remaining <= 0 || Pitch <= 0 || PixelStride <= 0 ||
			X < 0 || Y < 0 || Width <= 0 || Height <= 0 || int64_t(Position) + Remaining > Capacity)
		{
			return false;
		}
		const uint64_t RowEnd = (uint64_t(X) + Width - 1) * uint32_t(PixelStride) + 1;
		const uint64_t Start = uint64_t(Y) * uint32_t(Pitch) + uint64_t(X) * uint32_t(PixelStride);
		const uint64_t End = (uint64_t(Y) + Height - 1) * uint32_t(Pitch) + RowEnd;
		if (RowEnd > uint32_t(Pitch) || End > uint32_t(Remaining))
		{
			return false;
		}
		Out =
		{
			Base + Position + Start,
			uint64_t(Remaining) - Start,
			uint32_t(Pitch),
			uint32_t(PixelStride),
			uint32_t(Width),
			uint32_t(Height)
		};
		return true;
	}

	inline bool Validate(const FSource& Src, const FDestination& Dst)
	{
		if (!Src.Data || !Dst.Data || !Src.Width || !Src.Height || !Src.PixelStride || !Src.Pitch || Dst.Pitch < Src.Width)
		{
			return false;
		}
		const uint64_t RowBytes = uint64_t(Src.Width - 1) * Src.PixelStride + 1;
		return RowBytes <= Src.Pitch && uint64_t(Src.Height - 1) * Src.Pitch + RowBytes <= Src.Size &&
			uint64_t(Src.Height - 1) * Dst.Pitch + Src.Width <= Dst.Size;
	}

	// Destination bytes must be disjoint from source bytes and the plane descriptors.
	inline void CopyPlane(const FSource& Src, const FDestination& Dst)
	{
		const uint8_t* RESTRICT Source = Src.Data;
		uint8_t* RESTRICT Destination = Dst.Data;
		if (Src.PixelStride == 1)
		{
			for (uint32_t Y = 0; Y < Src.Height; ++Y)
			{
				FMemory::Memcpy(Destination + uint64_t(Y) * Dst.Pitch, Source + uint64_t(Y) * Src.Pitch, Src.Width);
			}
			return;
		}

		for (uint32_t Y = 0; Y < Src.Height; ++Y)
		{
			const uint8_t* In = Source + uint64_t(Y) * Src.Pitch;
			uint8_t* Out = Destination + uint64_t(Y) * Dst.Pitch;
			for (uint32_t X = 0; X < Src.Width; ++X)
			{
				Out[X] = In[uint64_t(X) * Src.PixelStride];
			}
		}
	}

	// Output planes must not overlap each other, source bytes, or plane descriptors.
	// Read-only source planes may overlap, as with interleaved U/V views.
	inline bool Copy(const FSource (&Src)[3], const FDestination (&Dst)[3])
	{
		// Validate every plane before writing any destination byte.
		if (!Validate(Src[0], Dst[0]) || !Validate(Src[1], Dst[1]) || !Validate(Src[2], Dst[2]) ||
			Src[1].Width != (uint64_t(Src[0].Width) + 1) / 2 || Src[1].Height != (uint64_t(Src[0].Height) + 1) / 2 ||
			Src[1].Width != Src[2].Width || Src[1].Height != Src[2].Height)
		{
			return false;
		}
		CopyPlane(Src[0], Dst[0]);
		const FSource& U = Src[1];
		const FSource& V = Src[2];
#if defined(__aarch64__)
		const uintptr_t UP = reinterpret_cast<uintptr_t>(U.Data);
		const uintptr_t VP = reinterpret_cast<uintptr_t>(V.Data);
		const bool bVU = UP > VP && UP - VP == 1;
		const bool bPaired = U.PixelStride == 2 && V.PixelStride == 2 && U.Pitch == V.Pitch &&
			(bVU || (VP > UP && VP - UP == 1));
		if (bPaired)
		{
			const FSource& Low = bVU ? V : U;
			const FSource& High = bVU ? U : V;
			const FDestination& LowDst = bVU ? Dst[2] : Dst[1];
			const FDestination& HighDst = bVU ? Dst[1] : Dst[2];
			uint8_t* RESTRICT LowDestination = LowDst.Data;
			uint8_t* RESTRICT HighDestination = HighDst.Data;
			for (uint32_t Y = 0; Y < Low.Height; ++Y)
			{
				const uint64_t SourceOffset = uint64_t(Y) * Low.Pitch;
				const uint8_t* LowRow = Low.Data + SourceOffset;
				const uint8_t* HighRow = High.Data + SourceOffset;
				uint8_t* LowOut = LowDestination + uint64_t(Y) * LowDst.Pitch;
				uint8_t* HighOut = HighDestination + uint64_t(Y) * HighDst.Pitch;
				// A public view may exclude the other plane's last byte. Never vector-read beyond it.
				const uint64_t Pairs = std::min(uint64_t(Low.Width), (Low.Size - SourceOffset) / 2);
				uint32_t X = 0;
				for (; uint64_t(X) + 16 <= Pairs; X += 16)
				{
					const uint8x16_t A = vld1q_u8(LowRow + uint64_t(X) * 2);
					const uint8x16_t B = vld1q_u8(LowRow + uint64_t(X) * 2 + 16);
					vst1q_u8(LowOut + X, vuzp1q_u8(A, B));
					vst1q_u8(HighOut + X, vuzp2q_u8(A, B));
				}
				for (; X < Low.Width; ++X)
				{
					LowOut[X] = LowRow[uint64_t(X) * 2];
					HighOut[X] = HighRow[uint64_t(X) * 2];
				}
			}
			return true;
		}
#endif
		CopyPlane(U, Dst[1]);
		CopyPlane(V, Dst[2]);
		return true;
	}
}
