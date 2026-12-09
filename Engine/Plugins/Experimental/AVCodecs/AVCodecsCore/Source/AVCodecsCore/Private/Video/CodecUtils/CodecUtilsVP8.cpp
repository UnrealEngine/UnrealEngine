// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Video/CodecUtils/CodecUtilsVP8.h"

namespace UE::AVCodecCore::VP8
{
	namespace
	{
		// update_segmentation(), RFC 6386 section 9.3. Not needed downstream, but it sits before the quantizer so it must be consumed exactly.
		void SkipUpdateSegmentation(FBoolDecoder& Bool)
		{
			const uint32 UpdateMbSegmentationMap = Bool.ReadLiteral(1);
			const uint32 UpdateSegmentFeatureData = Bool.ReadLiteral(1);

			if (UpdateSegmentFeatureData == 1)
			{
				Bool.ReadLiteral(1); // segment_feature_mode

				for (int32 Index = 0; Index < 4; ++Index)
				{
					if (Bool.ReadLiteral(1) == 1) // quantizer_update
					{
						Bool.ReadSignedLiteral(7); // quantizer_update_value and sign
					}
				}

				for (int32 Index = 0; Index < 4; ++Index)
				{
					if (Bool.ReadLiteral(1) == 1) // loop_filter_update
					{
						Bool.ReadSignedLiteral(6); // lf_update_value and sign
					}
				}
			}

			if (UpdateMbSegmentationMap == 1)
			{
				for (int32 Index = 0; Index < 3; ++Index)
				{
					if (Bool.ReadLiteral(1) == 1) // segment_prob_update
					{
						Bool.ReadLiteral(8); // segment_prob
					}
				}
			}
		}

		// mb_lf_adjustments(), RFC 6386 section 9.4.
		void SkipMbLfAdjustments(FBoolDecoder& Bool)
		{
			if (Bool.ReadLiteral(1) == 1) // loop_filter_adj_enable
			{
				if (Bool.ReadLiteral(1) == 1) // mode_ref_lf_delta_update
				{
					for (int32 Index = 0; Index < 8; ++Index)
					{
						if (Bool.ReadLiteral(1) == 1) // delta_update
						{
							Bool.ReadSignedLiteral(6); // delta_magnitude and sign
						}
					}
				}
			}
		}
	} // namespace

	FAVResult ParseHeader(const uint8* Data, uint64 Size, Header_t& OutHeader)
	{
		// Uncompressed data chunk: a three byte frame tag, plus seven more bytes on a key frame.
		if (Data == nullptr || Size < 3)
		{
			return FAVResult(EAVResult::Error, TEXT("Packet is too small to contain a VP8 frame tag"), TEXT("VP8"));
		}

		const uint32 FrameTag = static_cast<uint32>(Data[0]) | (static_cast<uint32>(Data[1]) << 8) | (static_cast<uint32>(Data[2]) << 16);

		// The flag is inverted: 0 means key frame.
		OutHeader.key_frame = (FrameTag & 1) == 0 ? 1 : 0;
		OutHeader.version = (FrameTag >> 1) & 7;
		OutHeader.show_frame = (FrameTag >> 4) & 1;
		OutHeader.first_part_size = (FrameTag >> 5) & 0x7FFFF;

		uint64 Offset = 3;
		if (OutHeader.key_frame == 1)
		{
			if (Size < 10)
			{
				return FAVResult(EAVResult::Error, TEXT("Packet is too small to contain a VP8 key frame header"), TEXT("VP8"));
			}

			if (Data[3] != 0x9D || Data[4] != 0x01 || Data[5] != 0x2A)
			{
				return FAVResult(EAVResult::Error, TEXT("VP8 key frame start code was not 9d 01 2a"), TEXT("VP8"));
			}

			OutHeader.FrameWidth = static_cast<uint16>((static_cast<uint32>(Data[6]) | (static_cast<uint32>(Data[7]) << 8)) & 0x3FFF);
			OutHeader.horizontal_scale = Data[7] >> 6;
			OutHeader.FrameHeight = static_cast<uint16>((static_cast<uint32>(Data[8]) | (static_cast<uint32>(Data[9]) << 8)) & 0x3FFF);
			OutHeader.vertical_scale = Data[9] >> 6;

			Offset = 10;
		}

		if (Offset >= Size)
		{
			return FAVResult(EAVResult::Error, TEXT("VP8 packet contains no first partition"), TEXT("VP8"));
		}

		FBoolDecoder Bool(Data + Offset, Size - Offset);

		if (OutHeader.key_frame == 1)
		{
			OutHeader.color_space = static_cast<uint8>(Bool.ReadLiteral(1));
			OutHeader.clamping_type = static_cast<uint8>(Bool.ReadLiteral(1));
		}

		OutHeader.segmentation_enabled = static_cast<uint8>(Bool.ReadLiteral(1));
		if (OutHeader.segmentation_enabled == 1)
		{
			SkipUpdateSegmentation(Bool);
		}

		OutHeader.filter_type = static_cast<uint8>(Bool.ReadLiteral(1));
		OutHeader.loop_filter_level = static_cast<uint8>(Bool.ReadLiteral(6));
		OutHeader.sharpness_level = static_cast<uint8>(Bool.ReadLiteral(3));

		SkipMbLfAdjustments(Bool);

		OutHeader.log2_nbr_of_DCT_partitions = static_cast<uint8>(Bool.ReadLiteral(2));

		// quant_indices() opens with the base index; the per-plane deltas that follow are not read.
		OutHeader.y_ac_qi = static_cast<uint8>(Bool.ReadLiteral(7));

		if (Bool.HasOverrun())
		{
			return FAVResult(EAVResult::Error, TEXT("Ran out of data while parsing the VP8 first partition"), TEXT("VP8"));
		}

		OutHeader.bHasQuantIndices = true;

		return EAVResult::Success;
	}
} // namespace UE::AVCodecCore::VP8
