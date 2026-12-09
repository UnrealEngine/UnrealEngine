// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Utils/BitstreamReader.h"

#include "AVResult.h"
#include "Video/VideoPacket.h"

enum class EAV1Profile : uint8
{
	Auto,
	Main,
	// We currently don't support these other profiles
	// High,
	// Professional,
	MAX
};

/**
 * Names in this namespace mirror the AV1 specification so the parser can be read against it directly.
 * Coded syntax elements keep their spec spelling (base_q_idx), derived variables keep the spec's
 * CamelCase (FrameWidth), and the constants of section 3 keep their ALL_CAPS. Anything added for our own
 * bookkeeping rather than defined by the spec uses Epic naming (bHasQuantizationParams).
 */
namespace UE::AVCodecCore::AV1
{
	// Section 3, "Symbols and abbreviated terms".
	inline constexpr uint32 NUM_REF_FRAMES = 8;
	inline constexpr uint32 REFS_PER_FRAME = 7;
	inline constexpr uint32 PRIMARY_REF_NONE = 7;
	inline constexpr uint32 SUPERRES_NUM = 8;
	inline constexpr uint32 SUPERRES_DENOM_MIN = 9;
	inline constexpr uint32 SUPERRES_DENOM_BITS = 3;
	inline constexpr uint32 SELECT_SCREEN_CONTENT_TOOLS = 2;
	inline constexpr uint32 SELECT_INTEGER_MV = 2;
	inline constexpr uint32 MAX_TILE_WIDTH = 4096;
	inline constexpr uint32 MAX_TILE_AREA = 4096 * 2304;
	inline constexpr uint32 MAX_TILE_COLS = 64;
	inline constexpr uint32 MAX_TILE_ROWS = 64;

	// Reference frame names, section 6.10.24. Indices into ref_frame_idx are these minus LAST_FRAME.
	inline constexpr uint32 LAST_FRAME = 1;
	inline constexpr uint32 LAST2_FRAME = 2;
	inline constexpr uint32 LAST3_FRAME = 3;
	inline constexpr uint32 GOLDEN_FRAME = 4;
	inline constexpr uint32 BWDREF_FRAME = 5;
	inline constexpr uint32 ALTREF2_FRAME = 6;
	inline constexpr uint32 ALTREF_FRAME = 7;

	enum class EObuType : uint8
	{
		Reserved0 = 0,
		SequenceHeader = 1,
		TemporalDelimiter = 2,
		FrameHeader = 3,
		TileGroup = 4,
		Metadata = 5,
		Frame = 6,
		RedundantFrameHeader = 7,
		TileList = 8,
		Padding = 15,
	};

	enum class EFrameType : uint8
	{
		Key = 0,
		Inter = 1,
		IntraOnly = 2,
		Switch = 3,
	};

	struct ObuHeader_t
	{
		EObuType Type = EObuType::Reserved0;
		uint8	 extension_flag = 0;
		uint8	 has_size_field = 0;
		uint8	 temporal_id = 0;
		uint8	 spatial_id = 0;
	};

	/**
	 * The subset of sequence_header_obu() (section 5.5.1) that the frame header depends on.
	 * Arrives on its own OBU and governs every frame after it, so it is retained between packets.
	 * Mirrors how FVideoDecoderConfigH264 retains SPS and PPS.
	 */
	struct SequenceHeader_t
	{
		uint8 seq_profile = 0;
		uint8 still_picture = 0;
		uint8 reduced_still_picture_header = 0;

		uint8  decoder_model_info_present_flag = 0;
		uint8  equal_picture_interval = 0;
		uint8  buffer_delay_length_minus_1 = 0;
		uint8  buffer_removal_time_length_minus_1 = 0;
		uint8  frame_presentation_time_length_minus_1 = 0;
		uint32 operating_points_cnt_minus_1 = 0;
		uint32 operating_point_idc[32] = {};
		uint8  decoder_model_present_for_this_op[32] = {};

		uint8  frame_width_bits_minus_1 = 0;
		uint8  frame_height_bits_minus_1 = 0;
		uint32 max_frame_width_minus_1 = 0;
		uint32 max_frame_height_minus_1 = 0;

		uint8 frame_id_numbers_present_flag = 0;
		uint8 delta_frame_id_length_minus_2 = 0;
		uint8 additional_frame_id_length_minus_1 = 0;

		uint8 use_128x128_superblock = 0;
		uint8 enable_order_hint = 0;
		uint8 enable_ref_frame_mvs = 0;
		uint8 seq_force_screen_content_tools = SELECT_SCREEN_CONTENT_TOOLS;
		uint8 seq_force_integer_mv = SELECT_INTEGER_MV;
		uint8 OrderHintBits = 0;

		uint8 enable_superres = 0;
		uint8 film_grain_params_present = 0;

		// color_config()
		uint8 BitDepth = 8;
		uint8 mono_chrome = 0;
		uint8 subsampling_x = 1;
		uint8 subsampling_y = 1;
		uint8 separate_uv_delta_q = 0;

		bool bIsValid = false;
	};

	/**
	 * The eight reference slots, as maintained by reference_frame_update() (section 7.20).
	 * frame_size_with_refs() can inherit a frame size rather than coding it, and the tile info that follows is
	 * sized from the result, so the slots have to be tracked to stay bit aligned rather than just to report a size.
	 * Order hints and frame types are tracked because set_frame_refs() (section 7.8) derives ref_frame_idx from
	 * them when a frame uses short signalling, and showing an existing key frame resets every slot.
	 */
	struct ReferenceFrameState_t
	{
		uint32	   RefUpscaledWidth[NUM_REF_FRAMES] = {};
		uint32	   RefFrameWidth[NUM_REF_FRAMES] = {};
		uint32	   RefFrameHeight[NUM_REF_FRAMES] = {};
		uint32	   RefRenderWidth[NUM_REF_FRAMES] = {};
		uint32	   RefRenderHeight[NUM_REF_FRAMES] = {};
		uint32	   RefOrderHint[NUM_REF_FRAMES] = {};
		EFrameType RefFrameType[NUM_REF_FRAMES] = {};
		uint8	   RefValid[NUM_REF_FRAMES] = {};
	};

	/** The part of uncompressed_header() (section 5.9.2) needed to reach the frame's quantizer. */
	struct FrameHeader_t
	{
		EFrameType frame_type = EFrameType::Key;
		uint8	   show_existing_frame = 0;
		uint8	   frame_to_show_map_idx = 0;
		uint8	   show_frame = 0;
		uint8	   error_resilient_mode = 0;
		uint8	   disable_cdf_update = 0;
		uint8	   allow_screen_content_tools = 0;
		uint8	   force_integer_mv = 0;
		uint8	   frame_size_override_flag = 0;
		uint8	   primary_ref_frame = PRIMARY_REF_NONE;
		uint8	   refresh_frame_flags = 0;
		uint8	   allow_intrabc = 0;
		uint8	   use_ref_frame_mvs = 0;
		uint8	   ref_frame_idx[REFS_PER_FRAME] = {};
		uint32	   OrderHint = 0;
		bool	   bFrameIsIntra = false;

		uint32 FrameWidth = 0;
		uint32 FrameHeight = 0;
		uint32 UpscaledWidth = 0;
		uint32 RenderWidth = 0;
		uint32 RenderHeight = 0;
		uint32 MiCols = 0;
		uint32 MiRows = 0;

		uint32 TileColsLog2 = 0;
		uint32 TileRowsLog2 = 0;

		// quantization_params(). base_q_idx is the frame's quantizer index, 0-255.
		uint8 base_q_idx = 0;
		bool  bHasQuantizationParams = false;
	};

	/** Read a variable length unsigned integer, section 4.10.5 leb128(). */
	FAVResult ReadLeb128(FBitstreamReader& Bitstream, uint64& OutValue);

	/** Read a variable length unsigned integer, section 4.10.3 uvlc(). */
	FAVResult ReadUvlc(FBitstreamReader& Bitstream, uint32& OutValue);

	/** Read a non-symmetric unsigned integer in the range [0, N), section 4.10.7 ns(). */
	uint32 ReadNs(FBitstreamReader& Bitstream, uint32 N);

	FAVResult ParseObuHeader(FBitstreamReader& Bitstream, ObuHeader_t& OutHeader);
	FAVResult ParseSequenceHeader(FBitstreamReader& Bitstream, SequenceHeader_t& OutHeader);

	/**
	 * Read uncompressed_header() (section 5.9.2) as far as base_q_idx, then apply reference_frame_update()
	 * (section 7.20) to RefState. Every frame in a temporal unit must be passed through this in decode order,
	 * including ones whose quantizer is not wanted, or the slot state the next frame inherits from goes stale.
	 * @return Warning for a show_existing_frame, which replays a decoded buffer and codes no quantizer of its own.
	 */
	FAVResult ParseFrameHeader(FBitstreamReader& Bitstream, const SequenceHeader_t& Sequence, const ObuHeader_t& Obu, ReferenceFrameState_t& RefState, FrameHeader_t& OutHeader);

	/**
	 * Walk every OBU in a temporal unit, updating Sequence and RefState, and return the first frame header
	 * that carries a quantizer. Later frames in the unit are still parsed for their side effects on RefState.
	 * @param Sequence Carried between calls, since a stream joined mid-flight cannot be parsed until a sequence header arrives.
	 * @return Success only when a frame header carrying a quantizer was parsed.
	 */
	FAVResult ParseTemporalUnit(const uint8* Data, uint64 Size, SequenceHeader_t& Sequence, ReferenceFrameState_t& RefState, FrameHeader_t& OutHeader);
} // namespace UE::AVCodecCore::AV1
