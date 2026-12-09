// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Utils/BitstreamReader.h"
#include "AVResult.h"

namespace UE::AVCodecCore::VP8
{
	enum class EDenoiserState : uint32
	{
		DenoiserOff,
		DenoiserOnYOnly,
		DenoiserOnYUV,
		DenoiserOnYUVAggressive,
		// Adaptive mode defaults to DenoiserOnYUV on key frame, but may switch
		// to DenoiserOnYUVAggressive based on a computed noise metric.
		DenoiserOnAdaptive
	};

	enum class EBufferFlags : uint8
	{
		None = 0b00,
		Reference = 0b01,
		Update = 0b10,
		ReferenceAndUpdate = Reference | Update,
	};

	ENUM_CLASS_FLAGS(EBufferFlags);

	enum class EBufferType : int
	{
		Last = 0b00,
		Golden = 0b01,
		Arf = 0b10,
		Count
	};

	ENUM_CLASS_FLAGS(EBufferType);

	struct FVP8FrameConfig
	{
		static FVP8FrameConfig GetIntraFrameConfig()
		{
			FVP8FrameConfig FrameConfig = FVP8FrameConfig(EBufferFlags::Update, EBufferFlags::Update, EBufferFlags::Update);
			return FrameConfig;
		}

		FVP8FrameConfig()
			: LastBufferFlags(EBufferFlags::None)
			, GoldenBufferFlags(EBufferFlags::None)
			, ArfBufferFlags(EBufferFlags::None)
		{
		}

		FVP8FrameConfig(EBufferFlags Last, EBufferFlags Golden, EBufferFlags Arf)
			: LastBufferFlags(Last)
			, GoldenBufferFlags(Golden)
			, ArfBufferFlags(Arf)
		{
		}

		bool References(EBufferType Buffer) const
		{
			switch (Buffer)
			{
				case EBufferType::Last:
					return static_cast<uint8>(LastBufferFlags & EBufferFlags::Reference) != 0;
				case EBufferType::Golden:
					return static_cast<uint8>(GoldenBufferFlags & EBufferFlags::Reference) != 0;
				case EBufferType::Arf:
					return static_cast<uint8>(ArfBufferFlags & EBufferFlags::Reference) != 0;
				case EBufferType::Count:
					break;
			}
			return false;
		}

		bool Updates(EBufferType Buffer) const
		{
			switch (Buffer)
			{
				case EBufferType::Last:
					return static_cast<uint8>(LastBufferFlags & EBufferFlags::Update) != 0;
				case EBufferType::Golden:
					return static_cast<uint8>(GoldenBufferFlags & EBufferFlags::Update) != 0;
				case EBufferType::Arf:
					return static_cast<uint8>(ArfBufferFlags & EBufferFlags::Update) != 0;
				case EBufferType::Count:
					break;
			}
			return false;
		}

		bool IntraFrame() const
		{
			// Intra frames do not reference any buffers, and update all buffers.
			return LastBufferFlags == EBufferFlags::Update && GoldenBufferFlags == EBufferFlags::Update && ArfBufferFlags == EBufferFlags::Update;
		}

		EBufferFlags LastBufferFlags;
		EBufferFlags GoldenBufferFlags;
		EBufferFlags ArfBufferFlags;
	};

	/**
	 * Boolean entropy decoder, as specified in RFC 6386 section 7.3.
	 * VP8 codes everything after the uncompressed data chunk with this, so its frame header cannot be read with a plain bitstream reader.
	 * Reads past the end of the buffer are reported through HasOverrun rather than asserting, since the input is untrusted.
	 */
	class FBoolDecoder
	{
	public:
		FBoolDecoder(const uint8* InData, uint64 InSize)
			: Data(InData)
			, Size(InSize)
		{
			// The decoder is primed with two bytes of the partition.
			Value = static_cast<uint32>(ReadByte()) << 8;
			Value |= ReadByte();
		}

		/** Decode a single boolean with the given probability of being zero, out of 256. */
		uint32 ReadBool(uint8 Probability)
		{
			const uint32 Split = 1 + (((Range - 1) * Probability) >> 8);
			const uint32 BigSplit = Split << 8;

			uint32 Bit = 0;
			if (Value >= BigSplit)
			{
				Bit = 1;
				Range -= Split;
				Value -= BigSplit;
			}
			else
			{
				Range = Split;
			}

			while (Range < 128)
			{
				Value <<= 1;
				Range <<= 1;
				if (++BitCount == 8)
				{
					BitCount = 0;
					Value |= ReadByte();
				}
			}

			return Bit;
		}

		/** Decode an unsigned literal, which VP8 codes as NumBits uniformly distributed booleans. */
		uint32 ReadLiteral(uint32 NumBits)
		{
			uint32 Result = 0;
			for (uint32 Index = 0; Index < NumBits; ++Index)
			{
				Result = (Result << 1) | ReadBool(128);
			}

			return Result;
		}

		/** Decode a magnitude of NumBits followed by a sign bit. */
		int32 ReadSignedLiteral(uint32 NumBits)
		{
			const int32 Magnitude = static_cast<int32>(ReadLiteral(NumBits));
			return ReadBool(128) == 1 ? -Magnitude : Magnitude;
		}

		/** True if the decoder ran past the end of its buffer, which invalidates everything read since. */
		bool HasOverrun() const { return bOverran; }

	private:
		uint8 ReadByte()
		{
			if (Position >= Size)
			{
				bOverran = true;
				return 0;
			}

			return Data[Position++];
		}

		const uint8* Data = nullptr;
		uint64		 Size = 0;
		uint64		 Position = 0;
		uint32		 Range = 255;
		uint32		 Value = 0;
		int32		 BitCount = 0;
		bool		 bOverran = false;
	};

	struct Header_t
	{
		// Uncompressed data chunk
		uint8  key_frame = 0;
		uint8  version = 0;
		uint8  show_frame = 0;
		uint32 first_part_size = 0;

		uint16 FrameWidth = 0;
		uint16 FrameHeight = 0;
		uint8  horizontal_scale = 0;
		uint8  vertical_scale = 0;

		// First partition, boolean coded
		uint8 color_space = 0;
		uint8 clamping_type = 0;
		uint8 segmentation_enabled = 0;
		uint8 filter_type = 0;
		uint8 loop_filter_level = 0;
		uint8 sharpness_level = 0;
		uint8 log2_nbr_of_DCT_partitions = 0;

		// quant_indices(). y_ac_qi is the base quantizer index, 0-127, that the per-plane deltas apply against.
		uint8 y_ac_qi = 0;
		bool  bHasQuantIndices = false;
	};

	FAVResult ParseHeader(const uint8* Data, uint64 Size, Header_t& OutHeader);
} // namespace UE::AVCodecCore::VP8
