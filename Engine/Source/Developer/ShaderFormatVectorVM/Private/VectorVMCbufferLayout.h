// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Tuple.h"
#include "ShaderPreprocessTypes.h"

// ---------------------------------------------------------------------------
// Shared cbuffer layout types and utilities
//
// VectorVMSpirvToIR uses these
// to compute the flat constant-table layout from SPIR-V type tables and the HLSL-declared cbuffer sizes.
//
// The HLSL text parsing (ExtractCbufferDeclaredLayoutFromHlsl) is a workaround for two gaps that SPIR-V alone cannot
// fill:
//   1. DXC prunes unused cbuffers from SPIR-V entirely; the declared order and
//      sizes are still needed to correctly index into the runtime constant buffer.
//   2. SPIR-V carries D3D constant-buffer packing offsets (16-byte rows);
//      the VectorVM runtime uses plain C-struct sequential packing (4-byte aligned).
// This file is the designated location for any future replacement of the HLSL parsing approach (e.g. via the DXC
// reflection API).
// ---------------------------------------------------------------------------

// A single member of a cbuffer struct, with all SPIR-V type information pre-flattened by the caller.
struct FCbufferMemberInfo
{
	uint32  MemberIndex = 0;
	FString Name;

	// Byte offset within the struct. Starts as the D3D-packed value from OpMemberDecorate Offset; BuildCbufferLayout
	// overwrites this with the C-struct sequential offset when DeclaredMemberCStructOffsets is provided.
	uint32  ByteOffset  = 0;

	// Member size in bytes: VecCount > 1 ? VecCount * 4 : 4.
	// Computed by the caller from FSpvTypeInfo::VecCount.
	uint32  SizeBytes   = 0;
};

// One cbuffer block (uniform-buffer variable) or nested user-defined struct. Entries with VarId == 0 are nested struct
// types included only for the C-struct override pass; they do not receive a base offset assignment.
struct FCbufferVarInfo
{
	uint32  VarId = 0;     // SPIR-V ID of the uniform variable; 0 = nested struct
	FString StructName;    // Type name with "type." / "type_" prefix stripped
	TArray<FCbufferMemberInfo> Members;
};

// Output of BuildCbufferLayout.
struct FCbufferLayoutResult
{
	// Maps each top-level cbuffer variable ID to its base byte offset in the flat VVM constant table.
	TMap<uint32, uint32> UniformVarBaseOffsets;

	// Total size of all cbuffer data in bytes (literals follow immediately after).
	uint32 TotalSizeBytes = 0;

	// Non-empty when a cbuffer variable's position in the constant table is unknown; the layout is unusable.
	FString Error;
};

// ---------------------------------------------------------------------------
// BuildCbufferLayout
//
// Computes base offsets for every top-level cbuffer variable (InOutVars entries with VarId != 0, sorted by VarId for
// determinism) and, when DeclaredMemberCStructOffsets is provided, overrides FCbufferMemberInfo::ByteOffset in-place
// for all entries (both top-level and nested structs).
//
// After calling, the caller must propagate the updated ByteOffset values back to its own StructMemberByteOffsets map.
// ---------------------------------------------------------------------------
FCbufferLayoutResult BuildCbufferLayout(
	TArray<FCbufferVarInfo>&              InOutVars,
	const TArray<TPair<FString, uint32>>* DeclaredCbufferLayout,
	const TMap<FString, uint32>*          DeclaredMemberCStructOffsets);

// ---------------------------------------------------------------------------
// ExtractCbufferDeclaredLayoutFromHlsl
//
// Parses preprocessed HLSL text to extract:
//   - Return value: ordered (cbuffer name -> declared total size in bytes) in
//     HLSL declaration order, including any cbuffers DXC later prunes.
//   - OutMemberCStructOffsets: "CbufferName::MemberName" -> C-struct byte offset
//     for every member of every cbuffer (and nested user-defined struct).
//
// Uses HLSLcc's simple sequential C-struct packing: 4-byte aligned, no straddle rule, no per-row 16-byte matrix
// padding.
// ---------------------------------------------------------------------------
//
// Sets OutError when a cbuffer member's size cannot be determined: every later cbuffer, and the literals that follow
// the cbuffer data, would be misplaced.
// ---------------------------------------------------------------------------
TArray<TPair<FString, uint32>> ExtractCbufferDeclaredLayoutFromHlsl(
	const FShaderPreprocessOutput& PreprocessOutput,
	TMap<FString, uint32>&         OutMemberCStructOffsets,
	FString&                       OutError);
