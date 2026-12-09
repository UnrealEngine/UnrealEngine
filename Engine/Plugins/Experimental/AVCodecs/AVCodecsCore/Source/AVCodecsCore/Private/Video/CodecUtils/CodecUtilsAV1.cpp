// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Video/CodecUtils/CodecUtilsAV1.h"

// Section numbers refer to the AV1 Bitstream & Decoding Process Specification v1.0.0 with Errata 1.
// Only the path to quantization_params() is parsed, but every field before it must be consumed exactly or the read lands on the wrong bit.

namespace UE::AVCodecCore::AV1
{
	namespace
	{
		// Section 4.10.8 tile_log2(): smallest k such that (BlkSize << k) >= Target.
		uint32 TileLog2(uint32 BlkSize, uint32 Target)
		{
			uint32 K = 0;
			while ((BlkSize << K) < Target)
			{
				++K;
			}

			return K;
		}

		// Section 5.9.12 superres_params(). Modifies FrameWidth in place, as the spec does.
		void ParseSuperresParams(FBitstreamReader& Bitstream, const SequenceHeader_t& Sequence, FrameHeader_t& OutHeader)
		{
			uint32 UseSuperres = 0;
			if (Sequence.enable_superres == 1)
			{
				UseSuperres = Bitstream.ReadBits(1); // use_superres f(1)
			}

			uint32 SuperresDenom = SUPERRES_NUM;
			if (UseSuperres == 1)
			{
				SuperresDenom = Bitstream.ReadBits(SUPERRES_DENOM_BITS) + SUPERRES_DENOM_MIN; // coded_denom
			}

			OutHeader.UpscaledWidth = OutHeader.FrameWidth;
			OutHeader.FrameWidth = (OutHeader.UpscaledWidth * SUPERRES_NUM + (SuperresDenom / 2)) / SuperresDenom;
		}

		// Section 5.9.9 compute_image_size().
		void ComputeImageSize(FrameHeader_t& OutHeader)
		{
			OutHeader.MiCols = 2 * ((OutHeader.FrameWidth + 7) >> 3);
			OutHeader.MiRows = 2 * ((OutHeader.FrameHeight + 7) >> 3);
		}

		// Section 5.9.5 frame_size().
		void ParseFrameSize(FBitstreamReader& Bitstream, const SequenceHeader_t& Sequence, FrameHeader_t& OutHeader)
		{
			if (OutHeader.frame_size_override_flag == 1)
			{
				OutHeader.FrameWidth = Bitstream.ReadBits(Sequence.frame_width_bits_minus_1 + 1) + 1;	// frame_width_minus_1
				OutHeader.FrameHeight = Bitstream.ReadBits(Sequence.frame_height_bits_minus_1 + 1) + 1; // frame_height_minus_1
			}
			else
			{
				OutHeader.FrameWidth = Sequence.max_frame_width_minus_1 + 1;
				OutHeader.FrameHeight = Sequence.max_frame_height_minus_1 + 1;
			}

			ParseSuperresParams(Bitstream, Sequence, OutHeader);
			ComputeImageSize(OutHeader);
		}

		// Section 5.9.6 render_size().
		void ParseRenderSize(FBitstreamReader& Bitstream, FrameHeader_t& OutHeader)
		{
			if (Bitstream.ReadBits(1) == 1) // render_and_frame_size_different f(1)
			{
				OutHeader.RenderWidth = Bitstream.ReadBits(16) + 1;	 // render_width_minus_1
				OutHeader.RenderHeight = Bitstream.ReadBits(16) + 1; // render_height_minus_1
			}
			else
			{
				OutHeader.RenderWidth = OutHeader.UpscaledWidth;
				OutHeader.RenderHeight = OutHeader.FrameHeight;
			}
		}

		// Section 5.9.7 frame_size_with_refs().
		FAVResult ParseFrameSizeWithRefs(FBitstreamReader& Bitstream, const SequenceHeader_t& Sequence, const ReferenceFrameState_t& RefState, FrameHeader_t& OutHeader)
		{
			bool bFoundRef = false;
			for (uint32 Index = 0; Index < REFS_PER_FRAME; ++Index)
			{
				if (Bitstream.ReadBits(1) == 1) // found_ref f(1)
				{
					const uint8 Slot = OutHeader.ref_frame_idx[Index];
					if (Slot >= NUM_REF_FRAMES || RefState.RefValid[Slot] == 0)
					{
						// The size is inherited from a slot we have never seen written. Everything after
						// this depends on the frame dimensions, so there is no way to stay aligned.
						return FAVResult(EAVResult::Error, TEXT("frame_size_with_refs referenced an unpopulated slot"), TEXT("AV1"));
					}

					OutHeader.UpscaledWidth = RefState.RefUpscaledWidth[Slot];
					OutHeader.FrameWidth = OutHeader.UpscaledWidth;
					OutHeader.FrameHeight = RefState.RefFrameHeight[Slot];
					OutHeader.RenderWidth = RefState.RefRenderWidth[Slot];
					OutHeader.RenderHeight = RefState.RefRenderHeight[Slot];
					bFoundRef = true;
					break;
				}
			}

			if (!bFoundRef)
			{
				ParseFrameSize(Bitstream, Sequence, OutHeader);
				ParseRenderSize(Bitstream, OutHeader);
			}
			else
			{
				ParseSuperresParams(Bitstream, Sequence, OutHeader);
				ComputeImageSize(OutHeader);
			}

			return EAVResult::Success;
		}

		// Section 5.9.11 read_interpolation_filter().
		void ParseInterpolationFilter(FBitstreamReader& Bitstream)
		{
			if (Bitstream.ReadBits(1) == 0) // is_filter_switchable f(1)
			{
				Bitstream.ReadBits(2); // interpolation_filter f(2)
			}
		}

		// Section 5.9.15 tile_info(). Parsed purely to stay aligned; the tile layout is not used.
		void ParseTileInfo(FBitstreamReader& Bitstream, const SequenceHeader_t& Sequence, FrameHeader_t& OutHeader)
		{
			const uint32 SbCols = Sequence.use_128x128_superblock == 1 ? ((OutHeader.MiCols + 31) >> 5) : ((OutHeader.MiCols + 15) >> 4);
			const uint32 SbRows = Sequence.use_128x128_superblock == 1 ? ((OutHeader.MiRows + 31) >> 5) : ((OutHeader.MiRows + 15) >> 4);
			const uint32 SbShift = Sequence.use_128x128_superblock == 1 ? 5 : 4;
			const uint32 SbSize = SbShift + 2;

			const uint32 MaxTileWidthSb = MAX_TILE_WIDTH >> SbSize;
			uint32		 MaxTileAreaSb = MAX_TILE_AREA >> (2 * SbSize);
			const uint32 MinLog2TileCols = TileLog2(MaxTileWidthSb, SbCols);
			const uint32 MaxLog2TileCols = TileLog2(1, FMath::Min(SbCols, static_cast<uint32>(MAX_TILE_COLS)));
			const uint32 MaxLog2TileRows = TileLog2(1, FMath::Min(SbRows, static_cast<uint32>(MAX_TILE_ROWS)));
			const uint32 MinLog2Tiles = FMath::Max(MinLog2TileCols, TileLog2(MaxTileAreaSb, SbRows * SbCols));

			if (Bitstream.ReadBits(1) == 1) // uniform_tile_spacing_flag f(1)
			{
				OutHeader.TileColsLog2 = MinLog2TileCols;
				while (OutHeader.TileColsLog2 < MaxLog2TileCols)
				{
					if (Bitstream.ReadBits(1) == 0) // increment_tile_cols_log2 f(1)
					{
						break;
					}

					++OutHeader.TileColsLog2;
				}

				const uint32 MinLog2TileRows = MinLog2Tiles > OutHeader.TileColsLog2 ? MinLog2Tiles - OutHeader.TileColsLog2 : 0;
				OutHeader.TileRowsLog2 = MinLog2TileRows;
				while (OutHeader.TileRowsLog2 < MaxLog2TileRows)
				{
					if (Bitstream.ReadBits(1) == 0) // increment_tile_rows_log2 f(1)
					{
						break;
					}

					++OutHeader.TileRowsLog2;
				}
			}
			else
			{
				uint32 WidestTileSb = 0;
				uint32 StartSb = 0;
				uint32 TileCols = 0;
				for (; StartSb < SbCols; ++TileCols)
				{
					const uint32 MaxWidth = FMath::Min(SbCols - StartSb, MaxTileWidthSb);
					const uint32 SizeSb = ReadNs(Bitstream, MaxWidth) + 1; // width_in_sbs_minus_1 ns(maxWidth)
					WidestTileSb = FMath::Max(SizeSb, WidestTileSb);
					StartSb += SizeSb;
				}
				OutHeader.TileColsLog2 = TileLog2(1, TileCols);

				if (MinLog2Tiles > 0)
				{
					MaxTileAreaSb = (SbRows * SbCols) >> (MinLog2Tiles + 1);
				}
				else
				{
					MaxTileAreaSb = SbRows * SbCols;
				}

				const uint32 MaxTileHeightSb = FMath::Max(WidestTileSb > 0 ? MaxTileAreaSb / WidestTileSb : 1u, 1u);

				StartSb = 0;
				uint32 TileRows = 0;
				for (; StartSb < SbRows; ++TileRows)
				{
					const uint32 MaxHeight = FMath::Min(SbRows - StartSb, MaxTileHeightSb);
					const uint32 SizeSb = ReadNs(Bitstream, MaxHeight) + 1; // height_in_sbs_minus_1 ns(maxHeight)
					StartSb += SizeSb;
				}
				OutHeader.TileRowsLog2 = TileLog2(1, TileRows);
			}

			if (OutHeader.TileColsLog2 > 0 || OutHeader.TileRowsLog2 > 0)
			{
				Bitstream.ReadBits(OutHeader.TileRowsLog2 + OutHeader.TileColsLog2); // context_update_tile_id
				Bitstream.ReadBits(2);												 // tile_size_bytes_minus_1 f(2)
			}
		}

		// Section 5.5.2 color_config().
		void ParseColorConfig(FBitstreamReader& Bitstream, SequenceHeader_t& OutHeader)
		{
			const uint32 HighBitdepth = Bitstream.ReadBits(1); // high_bitdepth f(1)
			if (OutHeader.seq_profile == 2 && HighBitdepth == 1)
			{
				OutHeader.BitDepth = Bitstream.ReadBits(1) == 1 ? 12 : 10; // twelve_bit f(1)
			}
			else
			{
				OutHeader.BitDepth = HighBitdepth == 1 ? 10 : 8;
			}

			OutHeader.mono_chrome = OutHeader.seq_profile == 1 ? 0 : static_cast<uint8>(Bitstream.ReadBits(1)); // mono_chrome f(1)

			uint32 ColorPrimaries = 2;			// CP_UNSPECIFIED
			uint32 TransferCharacteristics = 2; // TC_UNSPECIFIED
			uint32 MatrixCoefficients = 2;		// MC_UNSPECIFIED
			if (Bitstream.ReadBits(1) == 1)		// color_description_present_flag f(1)
			{
				ColorPrimaries = Bitstream.ReadBits(8);
				TransferCharacteristics = Bitstream.ReadBits(8);
				MatrixCoefficients = Bitstream.ReadBits(8);
			}

			if (OutHeader.mono_chrome == 1)
			{
				Bitstream.ReadBits(1); // color_range f(1)
				OutHeader.subsampling_x = 1;
				OutHeader.subsampling_y = 1;
				OutHeader.separate_uv_delta_q = 0;
				return;
			}

			if (ColorPrimaries == 1 /* CP_BT_709 */ && TransferCharacteristics == 13 /* TC_SRGB */ && MatrixCoefficients == 0 /* MC_IDENTITY */)
			{
				OutHeader.subsampling_x = 0;
				OutHeader.subsampling_y = 0;
			}
			else
			{
				Bitstream.ReadBits(1); // color_range f(1)
				if (OutHeader.seq_profile == 0)
				{
					OutHeader.subsampling_x = 1;
					OutHeader.subsampling_y = 1;
				}
				else if (OutHeader.seq_profile == 1)
				{
					OutHeader.subsampling_x = 0;
					OutHeader.subsampling_y = 0;
				}
				else
				{
					if (OutHeader.BitDepth == 12)
					{
						OutHeader.subsampling_x = static_cast<uint8>(Bitstream.ReadBits(1)); // subsampling_x f(1)
						OutHeader.subsampling_y = OutHeader.subsampling_x == 1 ? static_cast<uint8>(Bitstream.ReadBits(1)) : 0;
					}
					else
					{
						OutHeader.subsampling_x = 1;
						OutHeader.subsampling_y = 0;
					}
				}

				if (OutHeader.subsampling_x == 1 && OutHeader.subsampling_y == 1)
				{
					Bitstream.ReadBits(2); // chroma_sample_position f(2)
				}
			}

			OutHeader.separate_uv_delta_q = static_cast<uint8>(Bitstream.ReadBits(1)); // separate_uv_delta_q f(1)
		}

		// Section 5.9.3 get_relative_dist(). Order hints wrap, so the comparison is done on a sign extended window.
		int32 GetRelativeDist(const SequenceHeader_t& Sequence, uint32 A, uint32 B)
		{
			if (Sequence.enable_order_hint == 0)
			{
				return 0;
			}

			const int32 Modulus = 1 << (Sequence.OrderHintBits - 1);
			const int32 Difference = static_cast<int32>(A) - static_cast<int32>(B);

			return (Difference & (Modulus - 1)) - (Difference & Modulus);
		}

		// Section 7.8, find_latest_backward(). The unused slot furthest ahead of the current frame.
		int32 FindLatestBackward(const int32* ShiftedOrderHints, const bool* bUsedFrame, int32 CurFrameHint)
		{
			int32 Ref = INDEX_NONE;
			int32 LatestOrderHint = 0;

			for (uint32 Index = 0; Index < NUM_REF_FRAMES; ++Index)
			{
				const int32 Hint = ShiftedOrderHints[Index];
				if (!bUsedFrame[Index] && Hint >= CurFrameHint && (Ref == INDEX_NONE || Hint >= LatestOrderHint))
				{
					Ref = static_cast<int32>(Index);
					LatestOrderHint = Hint;
				}
			}

			return Ref;
		}

		// Section 7.8, find_earliest_backward(). The unused slot least far ahead of the current frame.
		int32 FindEarliestBackward(const int32* ShiftedOrderHints, const bool* bUsedFrame, int32 CurFrameHint)
		{
			int32 Ref = INDEX_NONE;
			int32 EarliestOrderHint = 0;

			for (uint32 Index = 0; Index < NUM_REF_FRAMES; ++Index)
			{
				const int32 Hint = ShiftedOrderHints[Index];
				if (!bUsedFrame[Index] && Hint >= CurFrameHint && (Ref == INDEX_NONE || Hint < EarliestOrderHint))
				{
					Ref = static_cast<int32>(Index);
					EarliestOrderHint = Hint;
				}
			}

			return Ref;
		}

		// Section 7.8, find_latest_forward(). The unused slot most recently behind the current frame.
		int32 FindLatestForward(const int32* ShiftedOrderHints, const bool* bUsedFrame, int32 CurFrameHint)
		{
			int32 Ref = INDEX_NONE;
			int32 LatestOrderHint = 0;

			for (uint32 Index = 0; Index < NUM_REF_FRAMES; ++Index)
			{
				const int32 Hint = ShiftedOrderHints[Index];
				if (!bUsedFrame[Index] && Hint < CurFrameHint && (Ref == INDEX_NONE || Hint >= LatestOrderHint))
				{
					Ref = static_cast<int32>(Index);
					LatestOrderHint = Hint;
				}
			}

			return Ref;
		}

		/** ref_frame_idx is indexed by reference frame name minus LAST_FRAME, section 7.8. */
		constexpr uint32 RefSlot(uint32 RefFrameName)
		{
			return RefFrameName - LAST_FRAME;
		}

		/**
		 * Section 7.8 set_frame_refs(). A frame using short signalling codes only its last and golden slots and
		 * leaves the decoder to derive the other five from the order hints held against each slot.
		 * This reads no bits, but frame_size_with_refs() indexes ref_frame_idx, so skipping it desyncs the parse.
		 */
		void SetFrameRefs(const SequenceHeader_t& Sequence, const ReferenceFrameState_t& RefState, uint32 LastFrameIdx, uint32 GoldFrameIdx, FrameHeader_t& OutHeader)
		{
			// Short signalling is only read when enable_order_hint is set, which is the same condition under which
			// order_hint_bits_minus_1 is read, so OrderHintBits is always at least one by the time we get here.
			if (Sequence.OrderHintBits == 0)
			{
				return;
			}

			int32 RefFrameIdx[REFS_PER_FRAME];
			for (uint32 Index = 0; Index < REFS_PER_FRAME; ++Index)
			{
				RefFrameIdx[Index] = INDEX_NONE;
			}

			RefFrameIdx[RefSlot(LAST_FRAME)] = static_cast<int32>(LastFrameIdx);
			RefFrameIdx[RefSlot(GOLDEN_FRAME)] = static_cast<int32>(GoldFrameIdx);

			bool bUsedFrame[NUM_REF_FRAMES] = {};
			bUsedFrame[LastFrameIdx] = true;
			bUsedFrame[GoldFrameIdx] = true;

			const int32 CurFrameHint = 1 << (Sequence.OrderHintBits - 1);

			int32 ShiftedOrderHints[NUM_REF_FRAMES];
			for (uint32 Index = 0; Index < NUM_REF_FRAMES; ++Index)
			{
				ShiftedOrderHints[Index] = CurFrameHint + GetRelativeDist(Sequence, RefState.RefOrderHint[Index], OutHeader.OrderHint);
			}

			// The three backward references are assigned first, furthest ahead to nearest.
			int32 Ref = FindLatestBackward(ShiftedOrderHints, bUsedFrame, CurFrameHint);
			if (Ref != INDEX_NONE)
			{
				RefFrameIdx[RefSlot(ALTREF_FRAME)] = Ref;
				bUsedFrame[Ref] = true;
			}

			Ref = FindEarliestBackward(ShiftedOrderHints, bUsedFrame, CurFrameHint);
			if (Ref != INDEX_NONE)
			{
				RefFrameIdx[RefSlot(BWDREF_FRAME)] = Ref;
				bUsedFrame[Ref] = true;
			}

			Ref = FindEarliestBackward(ShiftedOrderHints, bUsedFrame, CurFrameHint);
			if (Ref != INDEX_NONE)
			{
				RefFrameIdx[RefSlot(ALTREF2_FRAME)] = Ref;
				bUsedFrame[Ref] = true;
			}

			// Whatever is left over is filled forwards, in the order the spec lists.
			static constexpr uint32 RefFrameList[REFS_PER_FRAME - 2] = { LAST2_FRAME, LAST3_FRAME, BWDREF_FRAME, ALTREF2_FRAME, ALTREF_FRAME };
			for (uint32 Index = 0; Index < UE_ARRAY_COUNT(RefFrameList); ++Index)
			{
				const uint32 RefFrame = RefFrameList[Index];
				if (RefFrameIdx[RefSlot(RefFrame)] == INDEX_NONE)
				{
					Ref = FindLatestForward(ShiftedOrderHints, bUsedFrame, CurFrameHint);
					if (Ref != INDEX_NONE)
					{
						RefFrameIdx[RefSlot(RefFrame)] = Ref;
						bUsedFrame[Ref] = true;
					}
				}
			}

			// Any slot still unassigned takes the earliest hint of all, used or not.
			int32 EarliestRef = INDEX_NONE;
			int32 EarliestOrderHint = 0;
			for (uint32 Index = 0; Index < NUM_REF_FRAMES; ++Index)
			{
				const int32 Hint = ShiftedOrderHints[Index];
				if (EarliestRef == INDEX_NONE || Hint < EarliestOrderHint)
				{
					EarliestRef = static_cast<int32>(Index);
					EarliestOrderHint = Hint;
				}
			}

			for (uint32 Index = 0; Index < REFS_PER_FRAME; ++Index)
			{
				if (RefFrameIdx[Index] == INDEX_NONE)
				{
					RefFrameIdx[Index] = EarliestRef;
				}

				OutHeader.ref_frame_idx[Index] = static_cast<uint8>(RefFrameIdx[Index]);
			}
		}

		/**
		 * Section 7.20 reference_frame_update(). Copies the frame into every slot its refresh_frame_flags names,
		 * so a later frame_size_with_refs() or set_frame_refs() has something to inherit from.
		 */
		void UpdateReferenceFrames(const FrameHeader_t& Header, ReferenceFrameState_t& RefState)
		{
			for (uint32 Slot = 0; Slot < NUM_REF_FRAMES; ++Slot)
			{
				if (((Header.refresh_frame_flags >> Slot) & 1) == 0)
				{
					continue;
				}

				RefState.RefUpscaledWidth[Slot] = Header.UpscaledWidth;
				RefState.RefFrameWidth[Slot] = Header.FrameWidth;
				RefState.RefFrameHeight[Slot] = Header.FrameHeight;
				RefState.RefRenderWidth[Slot] = Header.RenderWidth;
				RefState.RefRenderHeight[Slot] = Header.RenderHeight;
				RefState.RefOrderHint[Slot] = Header.OrderHint;
				RefState.RefFrameType[Slot] = Header.frame_type;
				RefState.RefValid[Slot] = 1;
			}
		}
	} // namespace

	FAVResult ReadLeb128(FBitstreamReader& Bitstream, uint64& OutValue)
	{
		OutValue = 0;
		for (uint32 Index = 0; Index < 8; ++Index)
		{
			if (Bitstream.NumBitsRemaining() < 8)
			{
				return FAVResult(EAVResult::Error, TEXT("Ran out of data reading a leb128"), TEXT("AV1"));
			}

			const uint64 Byte = Bitstream.ReadBits(8);
			OutValue |= (Byte & 0x7F) << (Index * 7);
			if ((Byte & 0x80) == 0)
			{
				return EAVResult::Success;
			}
		}

		return FAVResult(EAVResult::Error, TEXT("leb128 exceeded 8 bytes"), TEXT("AV1"));
	}

	FAVResult ReadUvlc(FBitstreamReader& Bitstream, uint32& OutValue)
	{
		uint32 LeadingZeros = 0;
		while (LeadingZeros < 32)
		{
			if (Bitstream.NumBitsRemaining() < 1)
			{
				return FAVResult(EAVResult::Error, TEXT("Ran out of data reading a uvlc"), TEXT("AV1"));
			}

			if (Bitstream.ReadBits(1) == 1)
			{
				break;
			}

			++LeadingZeros;
		}

		if (LeadingZeros >= 32)
		{
			OutValue = MAX_uint32;
			return EAVResult::Success;
		}

		OutValue = Bitstream.ReadBits(LeadingZeros) + (1u << LeadingZeros) - 1;

		return EAVResult::Success;
	}

	uint32 ReadNs(FBitstreamReader& Bitstream, uint32 N)
	{
		if (N <= 1)
		{
			return 0;
		}

		const uint32 W = FMath::FloorLog2(N) + 1;
		const uint32 M = (1u << W) - N;
		const uint32 V = Bitstream.ReadBits(W - 1);
		if (V < M)
		{
			return V;
		}

		return (V << 1) - M + Bitstream.ReadBits(1); // extra_bit f(1)
	}

	// Section 5.3.2 obu_header().
	FAVResult ParseObuHeader(FBitstreamReader& Bitstream, ObuHeader_t& OutHeader)
	{
		if (Bitstream.ReadBits(1) != 0) // obu_forbidden_bit f(1)
		{
			return FAVResult(EAVResult::Error, TEXT("obu_forbidden_bit was not zero"), TEXT("AV1"));
		}

		OutHeader.Type = static_cast<EObuType>(Bitstream.ReadBits(4)); // obu_type f(4)
		OutHeader.extension_flag = static_cast<uint8>(Bitstream.ReadBits(1));
		OutHeader.has_size_field = static_cast<uint8>(Bitstream.ReadBits(1));
		Bitstream.ReadBits(1); // obu_reserved_1bit f(1)

		if (OutHeader.extension_flag == 1)
		{
			OutHeader.temporal_id = static_cast<uint8>(Bitstream.ReadBits(3));
			OutHeader.spatial_id = static_cast<uint8>(Bitstream.ReadBits(2));
			Bitstream.ReadBits(3); // extension_header_reserved_3bits f(3)
		}

		return EAVResult::Success;
	}

	// Section 5.5.1 sequence_header_obu().
	FAVResult ParseSequenceHeader(FBitstreamReader& Bitstream, SequenceHeader_t& OutHeader)
	{
		OutHeader = SequenceHeader_t();

		OutHeader.seq_profile = static_cast<uint8>(Bitstream.ReadBits(3));
		if (OutHeader.seq_profile > 2)
		{
			return FAVResult(EAVResult::Error, TEXT("seq_profile was greater than 2"), TEXT("AV1"));
		}

		OutHeader.still_picture = static_cast<uint8>(Bitstream.ReadBits(1));
		OutHeader.reduced_still_picture_header = static_cast<uint8>(Bitstream.ReadBits(1));

		if (OutHeader.reduced_still_picture_header == 1)
		{
			Bitstream.ReadBits(5); // seq_level_idx[0] f(5)
		}
		else
		{
			if (Bitstream.ReadBits(1) == 1) // timing_info_present_flag f(1)
			{
				// timing_info(), section 5.5.3
				Bitstream.ReadBits(32); // num_units_in_display_tick
				Bitstream.ReadBits(32); // time_scale
				OutHeader.equal_picture_interval = static_cast<uint8>(Bitstream.ReadBits(1));
				if (OutHeader.equal_picture_interval == 1)
				{
					uint32 NumTicksPerPictureMinus1 = 0;
					if (ReadUvlc(Bitstream, NumTicksPerPictureMinus1).IsNotSuccess())
					{
						return FAVResult(EAVResult::Error, TEXT("Failed to read num_ticks_per_picture_minus_1"), TEXT("AV1"));
					}
				}

				OutHeader.decoder_model_info_present_flag = static_cast<uint8>(Bitstream.ReadBits(1));
				if (OutHeader.decoder_model_info_present_flag == 1)
				{
					// decoder_model_info(), section 5.5.4
					OutHeader.buffer_delay_length_minus_1 = static_cast<uint8>(Bitstream.ReadBits(5));
					Bitstream.ReadBits(32); // num_units_in_decoding_tick
					OutHeader.buffer_removal_time_length_minus_1 = static_cast<uint8>(Bitstream.ReadBits(5));
					OutHeader.frame_presentation_time_length_minus_1 = static_cast<uint8>(Bitstream.ReadBits(5));
				}
			}

			const uint32 InitialDisplayDelayPresentFlag = Bitstream.ReadBits(1); // initial_display_delay_present_flag f(1)
			OutHeader.operating_points_cnt_minus_1 = Bitstream.ReadBits(5);

			for (uint32 OpIndex = 0; OpIndex <= OutHeader.operating_points_cnt_minus_1 && OpIndex < 32; ++OpIndex)
			{
				OutHeader.operating_point_idc[OpIndex] = Bitstream.ReadBits(12);
				const uint32 SeqLevelIdx = Bitstream.ReadBits(5);
				if (SeqLevelIdx > 7)
				{
					Bitstream.ReadBits(1); // seq_tier f(1)
				}

				if (OutHeader.decoder_model_info_present_flag == 1)
				{
					OutHeader.decoder_model_present_for_this_op[OpIndex] = static_cast<uint8>(Bitstream.ReadBits(1));
					if (OutHeader.decoder_model_present_for_this_op[OpIndex] == 1)
					{
						// operating_parameters_info(), section 5.5.5
						Bitstream.ReadBits(OutHeader.buffer_delay_length_minus_1 + 1); // decoder_buffer_delay
						Bitstream.ReadBits(OutHeader.buffer_delay_length_minus_1 + 1); // encoder_buffer_delay
						Bitstream.ReadBits(1);										   // low_delay_mode_flag
					}
				}

				if (InitialDisplayDelayPresentFlag == 1)
				{
					if (Bitstream.ReadBits(1) == 1) // initial_display_delay_present_for_this_op f(1)
					{
						Bitstream.ReadBits(4); // initial_display_delay_minus_1 f(4)
					}
				}
			}
		}

		OutHeader.frame_width_bits_minus_1 = static_cast<uint8>(Bitstream.ReadBits(4));
		OutHeader.frame_height_bits_minus_1 = static_cast<uint8>(Bitstream.ReadBits(4));
		OutHeader.max_frame_width_minus_1 = Bitstream.ReadBits(OutHeader.frame_width_bits_minus_1 + 1);
		OutHeader.max_frame_height_minus_1 = Bitstream.ReadBits(OutHeader.frame_height_bits_minus_1 + 1);

		if (OutHeader.reduced_still_picture_header == 0)
		{
			OutHeader.frame_id_numbers_present_flag = static_cast<uint8>(Bitstream.ReadBits(1));
		}

		if (OutHeader.frame_id_numbers_present_flag == 1)
		{
			OutHeader.delta_frame_id_length_minus_2 = static_cast<uint8>(Bitstream.ReadBits(4));
			OutHeader.additional_frame_id_length_minus_1 = static_cast<uint8>(Bitstream.ReadBits(3));
		}

		OutHeader.use_128x128_superblock = static_cast<uint8>(Bitstream.ReadBits(1));
		Bitstream.ReadBits(1); // enable_filter_intra f(1)
		Bitstream.ReadBits(1); // enable_intra_edge_filter f(1)

		if (OutHeader.reduced_still_picture_header == 0)
		{
			Bitstream.ReadBits(1); // enable_interintra_compound f(1)
			Bitstream.ReadBits(1); // enable_masked_compound f(1)
			Bitstream.ReadBits(1); // enable_warped_motion f(1)
			Bitstream.ReadBits(1); // enable_dual_filter f(1)

			OutHeader.enable_order_hint = static_cast<uint8>(Bitstream.ReadBits(1));
			if (OutHeader.enable_order_hint == 1)
			{
				Bitstream.ReadBits(1); // enable_jnt_comp f(1)
				OutHeader.enable_ref_frame_mvs = static_cast<uint8>(Bitstream.ReadBits(1));
			}

			if (Bitstream.ReadBits(1) == 1) // seq_choose_screen_content_tools f(1)
			{
				OutHeader.seq_force_screen_content_tools = SELECT_SCREEN_CONTENT_TOOLS;
			}
			else
			{
				OutHeader.seq_force_screen_content_tools = static_cast<uint8>(Bitstream.ReadBits(1));
			}

			if (OutHeader.seq_force_screen_content_tools > 0)
			{
				if (Bitstream.ReadBits(1) == 1) // seq_choose_integer_mv f(1)
				{
					OutHeader.seq_force_integer_mv = SELECT_INTEGER_MV;
				}
				else
				{
					OutHeader.seq_force_integer_mv = static_cast<uint8>(Bitstream.ReadBits(1));
				}
			}
			else
			{
				OutHeader.seq_force_integer_mv = SELECT_INTEGER_MV;
			}

			if (OutHeader.enable_order_hint == 1)
			{
				OutHeader.OrderHintBits = static_cast<uint8>(Bitstream.ReadBits(3)) + 1; // order_hint_bits_minus_1
			}
		}

		OutHeader.enable_superres = static_cast<uint8>(Bitstream.ReadBits(1));
		Bitstream.ReadBits(1); // enable_cdef f(1)
		Bitstream.ReadBits(1); // enable_restoration f(1)

		ParseColorConfig(Bitstream, OutHeader);

		OutHeader.film_grain_params_present = static_cast<uint8>(Bitstream.ReadBits(1));

		OutHeader.bIsValid = true;

		return EAVResult::Success;
	}

	// Section 5.9.2 uncompressed_header(), parsed only as far as base_q_idx.
	FAVResult ParseFrameHeader(FBitstreamReader& Bitstream, const SequenceHeader_t& Sequence, const ObuHeader_t& Obu, ReferenceFrameState_t& RefState, FrameHeader_t& OutHeader)
	{
		if (!Sequence.bIsValid)
		{
			return FAVResult(EAVResult::Error, TEXT("No sequence header has been seen yet"), TEXT("AV1"));
		}

		OutHeader = FrameHeader_t();

		uint32 IdLen = 0;
		if (Sequence.frame_id_numbers_present_flag == 1)
		{
			IdLen = Sequence.additional_frame_id_length_minus_1 + Sequence.delta_frame_id_length_minus_2 + 3;
		}

		const uint8 AllFrames = static_cast<uint8>((1 << NUM_REF_FRAMES) - 1);

		if (Sequence.reduced_still_picture_header == 1)
		{
			OutHeader.frame_type = EFrameType::Key;
			OutHeader.bFrameIsIntra = true;
			OutHeader.show_frame = 1;
		}
		else
		{
			OutHeader.show_existing_frame = static_cast<uint8>(Bitstream.ReadBits(1));
			if (OutHeader.show_existing_frame == 1)
			{
				OutHeader.frame_to_show_map_idx = static_cast<uint8>(Bitstream.ReadBits(3));

				if (Sequence.decoder_model_info_present_flag == 1 && Sequence.equal_picture_interval == 0)
				{
					Bitstream.ReadBits(Sequence.frame_presentation_time_length_minus_1 + 1); // temporal_point_info()
				}

				if (Sequence.frame_id_numbers_present_flag == 1)
				{
					Bitstream.ReadBits(IdLen); // display_frame_id f(idLen)
				}

				// Showing a key frame republishes it into every slot, section 7.21. Skipping that would leave the
				// slots holding whatever preceded the key frame, which the next inter frame would then inherit from.
				OutHeader.frame_type = RefState.RefFrameType[OutHeader.frame_to_show_map_idx];
				if (OutHeader.frame_type == EFrameType::Key)
				{
					const uint8 Slot = OutHeader.frame_to_show_map_idx;

					OutHeader.refresh_frame_flags = AllFrames;
					OutHeader.UpscaledWidth = RefState.RefUpscaledWidth[Slot];
					OutHeader.FrameWidth = RefState.RefFrameWidth[Slot];
					OutHeader.FrameHeight = RefState.RefFrameHeight[Slot];
					OutHeader.RenderWidth = RefState.RefRenderWidth[Slot];
					OutHeader.RenderHeight = RefState.RefRenderHeight[Slot];
					OutHeader.OrderHint = RefState.RefOrderHint[Slot];

					UpdateReferenceFrames(OutHeader, RefState);
				}

				// Replays an already decoded frame and carries no quantizer of its own.
				return FAVResult(EAVResult::Warning, TEXT("show_existing_frame carries no quantizer"), TEXT("AV1"));
			}

			OutHeader.frame_type = static_cast<EFrameType>(Bitstream.ReadBits(2));
			OutHeader.bFrameIsIntra = OutHeader.frame_type == EFrameType::Key || OutHeader.frame_type == EFrameType::IntraOnly;
			OutHeader.show_frame = static_cast<uint8>(Bitstream.ReadBits(1));

			if (OutHeader.show_frame == 1 && Sequence.decoder_model_info_present_flag == 1 && Sequence.equal_picture_interval == 0)
			{
				Bitstream.ReadBits(Sequence.frame_presentation_time_length_minus_1 + 1); // temporal_point_info()
			}

			if (OutHeader.show_frame == 0)
			{
				Bitstream.ReadBits(1); // showable_frame f(1)
			}

			if (OutHeader.frame_type == EFrameType::Switch || (OutHeader.frame_type == EFrameType::Key && OutHeader.show_frame == 1))
			{
				OutHeader.error_resilient_mode = 1;
			}
			else
			{
				OutHeader.error_resilient_mode = static_cast<uint8>(Bitstream.ReadBits(1));
			}
		}

		OutHeader.disable_cdf_update = static_cast<uint8>(Bitstream.ReadBits(1));

		if (Sequence.seq_force_screen_content_tools == SELECT_SCREEN_CONTENT_TOOLS)
		{
			OutHeader.allow_screen_content_tools = static_cast<uint8>(Bitstream.ReadBits(1));
		}
		else
		{
			OutHeader.allow_screen_content_tools = Sequence.seq_force_screen_content_tools;
		}

		if (OutHeader.allow_screen_content_tools == 1)
		{
			if (Sequence.seq_force_integer_mv == SELECT_INTEGER_MV)
			{
				OutHeader.force_integer_mv = static_cast<uint8>(Bitstream.ReadBits(1));
			}
			else
			{
				OutHeader.force_integer_mv = Sequence.seq_force_integer_mv;
			}
		}

		if (OutHeader.bFrameIsIntra)
		{
			OutHeader.force_integer_mv = 1;
		}

		if (Sequence.frame_id_numbers_present_flag == 1)
		{
			Bitstream.ReadBits(IdLen); // current_frame_id f(idLen). mark_ref_frames() reads no bits.
		}

		if (OutHeader.frame_type == EFrameType::Switch)
		{
			OutHeader.frame_size_override_flag = 1;
		}
		else if (Sequence.reduced_still_picture_header == 1)
		{
			OutHeader.frame_size_override_flag = 0;
		}
		else
		{
			OutHeader.frame_size_override_flag = static_cast<uint8>(Bitstream.ReadBits(1));
		}

		OutHeader.OrderHint = Bitstream.ReadBits(Sequence.OrderHintBits); // order_hint f(OrderHintBits)

		if (OutHeader.bFrameIsIntra || OutHeader.error_resilient_mode == 1)
		{
			OutHeader.primary_ref_frame = PRIMARY_REF_NONE;
		}
		else
		{
			OutHeader.primary_ref_frame = static_cast<uint8>(Bitstream.ReadBits(3));
		}

		if (Sequence.decoder_model_info_present_flag == 1)
		{
			if (Bitstream.ReadBits(1) == 1) // buffer_removal_time_present_flag f(1)
			{
				for (uint32 OpIndex = 0; OpIndex <= Sequence.operating_points_cnt_minus_1 && OpIndex < 32; ++OpIndex)
				{
					if (Sequence.decoder_model_present_for_this_op[OpIndex] == 1)
					{
						const uint32 OpPtIdc = Sequence.operating_point_idc[OpIndex];
						const uint32 InTemporalLayer = (OpPtIdc >> Obu.temporal_id) & 1;
						const uint32 InSpatialLayer = (OpPtIdc >> (Obu.spatial_id + 8)) & 1;
						if (OpPtIdc == 0 || (InTemporalLayer == 1 && InSpatialLayer == 1))
						{
							Bitstream.ReadBits(Sequence.buffer_removal_time_length_minus_1 + 1); // buffer_removal_time
						}
					}
				}
			}
		}

		if (OutHeader.frame_type == EFrameType::Switch || (OutHeader.frame_type == EFrameType::Key && OutHeader.show_frame == 1))
		{
			OutHeader.refresh_frame_flags = AllFrames;
		}
		else
		{
			OutHeader.refresh_frame_flags = static_cast<uint8>(Bitstream.ReadBits(8));
		}

		if (!OutHeader.bFrameIsIntra || OutHeader.refresh_frame_flags != AllFrames)
		{
			if (OutHeader.error_resilient_mode == 1 && Sequence.enable_order_hint == 1)
			{
				for (uint32 Index = 0; Index < NUM_REF_FRAMES; ++Index)
				{
					const uint32 RefOrderHint = Bitstream.ReadBits(Sequence.OrderHintBits); // ref_order_hint[i]

					// The sender is telling us what it believes the slot holds. Disagreeing means we missed the
					// frame that wrote it, so the slot cannot be inherited from, section 5.9.2.
					if (RefOrderHint != RefState.RefOrderHint[Index])
					{
						RefState.RefValid[Index] = 0;
					}
				}
			}
		}

		if (OutHeader.bFrameIsIntra)
		{
			ParseFrameSize(Bitstream, Sequence, OutHeader);
			ParseRenderSize(Bitstream, OutHeader);

			if (OutHeader.allow_screen_content_tools == 1 && OutHeader.UpscaledWidth == OutHeader.FrameWidth)
			{
				OutHeader.allow_intrabc = static_cast<uint8>(Bitstream.ReadBits(1));
			}
		}
		else
		{
			uint32 FrameRefsShortSignaling = 0;
			if (Sequence.enable_order_hint == 1)
			{
				FrameRefsShortSignaling = Bitstream.ReadBits(1); // frame_refs_short_signaling f(1)
				if (FrameRefsShortSignaling == 1)
				{
					const uint32 LastFrameIdx = Bitstream.ReadBits(3); // last_frame_idx f(3)
					const uint32 GoldFrameIdx = Bitstream.ReadBits(3); // gold_frame_idx f(3)

					// Reads no bits, but it fills in ref_frame_idx, which frame_size_with_refs() below indexes.
					SetFrameRefs(Sequence, RefState, LastFrameIdx, GoldFrameIdx, OutHeader);
				}
			}

			for (uint32 Index = 0; Index < REFS_PER_FRAME; ++Index)
			{
				if (FrameRefsShortSignaling == 0)
				{
					OutHeader.ref_frame_idx[Index] = static_cast<uint8>(Bitstream.ReadBits(3)); // ref_frame_idx[i] f(3)
				}

				if (Sequence.frame_id_numbers_present_flag == 1)
				{
					Bitstream.ReadBits(Sequence.delta_frame_id_length_minus_2 + 2); // delta_frame_id_minus_1
				}
			}

			if (OutHeader.frame_size_override_flag == 1 && OutHeader.error_resilient_mode == 0)
			{
				if (ParseFrameSizeWithRefs(Bitstream, Sequence, RefState, OutHeader).IsNotSuccess())
				{
					return FAVResult(EAVResult::Error, TEXT("Failed to parse frame_size_with_refs"), TEXT("AV1"));
				}
			}
			else
			{
				ParseFrameSize(Bitstream, Sequence, OutHeader);
				ParseRenderSize(Bitstream, OutHeader);
			}

			if (OutHeader.force_integer_mv == 0)
			{
				Bitstream.ReadBits(1); // allow_high_precision_mv f(1)
			}

			ParseInterpolationFilter(Bitstream);

			Bitstream.ReadBits(1); // is_motion_mode_switchable f(1)

			if (OutHeader.error_resilient_mode == 0 && Sequence.enable_ref_frame_mvs == 1)
			{
				OutHeader.use_ref_frame_mvs = static_cast<uint8>(Bitstream.ReadBits(1));
			}

			// The OrderHints loop that follows reads no bits.
		}

		if (Sequence.reduced_still_picture_header == 0 && OutHeader.disable_cdf_update == 0)
		{
			Bitstream.ReadBits(1); // disable_frame_end_update_cdf f(1)
		}

		// init_non_coeff_cdfs(), setup_past_independence(), load_cdfs(), load_previous() and
		// motion_field_estimation() all read no bits.

		ParseTileInfo(Bitstream, Sequence, OutHeader);

		// quantization_params(), section 5.9.12. base_q_idx is its first field and all we need.
		if (Bitstream.NumBitsRemaining() < 8)
		{
			return FAVResult(EAVResult::Error, TEXT("Ran out of data before base_q_idx"), TEXT("AV1"));
		}

		OutHeader.base_q_idx = static_cast<uint8>(Bitstream.ReadBits(8));
		OutHeader.bHasQuantizationParams = true;

		// Everything past the quantizer is skipped, but the slot bookkeeping still has to run or the next
		// frame inherits stale sizes and hints from us.
		UpdateReferenceFrames(OutHeader, RefState);

		return EAVResult::Success;
	}

	FAVResult ParseTemporalUnit(const uint8* Data, uint64 Size, SequenceHeader_t& Sequence, ReferenceFrameState_t& RefState, FrameHeader_t& OutHeader)
	{
		if (Data == nullptr || Size == 0)
		{
			return FAVResult(EAVResult::Error, TEXT("Packet contained no data"), TEXT("AV1"));
		}

		// FBitstreamReader takes a mutable pointer despite only ever reading through it.
		uint8* const MutableData = const_cast<uint8*>(Data);

		bool bFoundQuantizer = false;

		uint64 Offset = 0;
		while (Offset < Size)
		{
			FBitstreamReader Bitstream(MutableData + Offset, Size - Offset);

			ObuHeader_t ObuHeader;
			if (ParseObuHeader(Bitstream, ObuHeader).IsNotSuccess() || Bitstream.HasOverrun())
			{
				return FAVResult(EAVResult::Error, TEXT("Failed to parse an OBU header"), TEXT("AV1"));
			}

			const uint64 HeaderBytes = ObuHeader.extension_flag == 1 ? 2 : 1;
			if (Size - Offset < HeaderBytes)
			{
				return FAVResult(EAVResult::Error, TEXT("OBU header extends past the end of the packet"), TEXT("AV1"));
			}

			uint64 PayloadSize = 0;
			uint64 SizeFieldBytes = 0;
			if (ObuHeader.has_size_field == 1)
			{
				const uint64 BitsBefore = Bitstream.NumBitsRemaining();
				if (ReadLeb128(Bitstream, PayloadSize).IsNotSuccess())
				{
					return FAVResult(EAVResult::Error, TEXT("Failed to read obu_size"), TEXT("AV1"));
				}

				SizeFieldBytes = (BitsBefore - Bitstream.NumBitsRemaining()) / 8;
			}
			else
			{
				// Without a size field the OBU runs to the end of the packet, section 5.3.1.
				PayloadSize = Size - Offset - HeaderBytes;
			}

			const uint64 PayloadOffset = Offset + HeaderBytes + SizeFieldBytes;
			if (PayloadOffset + PayloadSize > Size)
			{
				return FAVResult(EAVResult::Error, TEXT("OBU payload extends past the end of the packet"), TEXT("AV1"));
			}

			if (ObuHeader.Type == EObuType::SequenceHeader)
			{
				FBitstreamReader PayloadBitstream(MutableData + PayloadOffset, PayloadSize);
				if (ParseSequenceHeader(PayloadBitstream, Sequence).IsNotSuccess())
				{
					return FAVResult(EAVResult::Error, TEXT("Failed to parse sequence_header_obu"), TEXT("AV1"));
				}
			}
			else if (ObuHeader.Type == EObuType::FrameHeader || ObuHeader.Type == EObuType::Frame)
			{
				// An OBU_FRAME is a frame header immediately followed by a tile group, so the header is parsed
				// identically and the tile data ignored. OBU_REDUNDANT_FRAME_HEADER repeats a header already seen
				// and is deliberately not handled here, since replaying it would apply its slot update twice.
				FBitstreamReader PayloadBitstream(MutableData + PayloadOffset, PayloadSize);

				// Every frame is parsed, not just the first, because each one updates the reference slots that
				// the frames after it inherit their size and order hints from.
				FrameHeader_t	Header;
				const FAVResult Result = ParseFrameHeader(PayloadBitstream, Sequence, ObuHeader, RefState, Header);
				if (Result.IsSuccess())
				{
					// The first quantizer in the unit is the one reported; later frames are parsed for their side effects only.
					if (!bFoundQuantizer)
					{
						OutHeader = Header;
						bFoundQuantizer = true;
					}
				}
				else if (!Result.IsWarning())
				{
					// A header we could not read leaves the slot state unknowable, so nothing after it can be trusted.
					RefState = ReferenceFrameState_t();

					return FAVResult(EAVResult::Error, TEXT("Failed to parse a frame header"), TEXT("AV1"));
				}
			}

			Offset = PayloadOffset + PayloadSize;
		}

		if (!bFoundQuantizer)
		{
			return FAVResult(EAVResult::Warning, TEXT("Packet contained no frame header carrying a quantizer"), TEXT("AV1"));
		}

		return EAVResult::Success;
	}
} // namespace UE::AVCodecCore::AV1
