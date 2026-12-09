// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#define INSTANCE_CULLING_PRESERVE_INSTANCE_ORDER_BIT_MASK 1U
#define INSTANCE_CULLING_DYNAMIC_INSTANCE_DATA_OFFSET_BIT_MASK 2U

#define INSTANCE_CULLING_PAYLOAD_NUM_COMMON_BITS 2U

#define INSTANCE_CULLING_FLAGS_BITS (2u)
#define INSTANCE_CULLING_FLAGS_ALLOW_OCCLUSION_CULLING	(1u << 0u)
#define INSTANCE_CULLING_FLAGS_DRAW_ONLY_SELECTED		(1u << 1u)

#define INSTANCE_CULLING_MASK(Bits) ((1U << (Bits)) - 1U)

// Draw-relative primitive slot carried by both payload layouts
#define PAYLOAD_PRIMSLOT_UBO_BITS 8U

// FDrawCommandDesc packed bit layout in PackedData.x.
#define DRAW_CMD_DESC_WPO_BIT                  0U   // bMaterialUsesWorldPositionOffset
#define DRAW_CMD_DESC_ALWAYS_WPO_BIT           1U   // bMaterialAlwaysEvaluatesWorldPositionOffset
#define DRAW_CMD_DESC_DITHER_LOD_BIT           2U   // bMaterialUsesDitheredLODTransition
#define DRAW_CMD_DESC_LODINDEX_SHIFT           3U
#define DRAW_CMD_DESC_LODINDEX_BITS            4U   // [3..6]
#define DRAW_CMD_DESC_MINSS_SHIFT              7U
#define DRAW_CMD_DESC_MINSS_BITS               13U  // [7..19]
#define DRAW_CMD_DESC_MAXSS_SHIFT              20U
#define DRAW_CMD_DESC_MAXSS_BITS               12U  // [20..31] (one bit narrower than MinScreenSize)
// Screen sizes are stored fixed-point: packed as (value << FRAC_SHIFT), recovered as (stored / (1<<FRAC_SHIFT)).
#define DRAW_CMD_DESC_SCREENSIZE_FRAC_SHIFT    10U
#define DRAW_CMD_DESC_MASK(Bits)               ((1U << (Bits)) - 1U)