// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ProtoCore/ProtoWireType.h"

namespace UE::Proto
{
	// Maximum nesting depth of sub-messages plus groups accepted by FProtoReader (libprotobuf default).
	static constexpr int32 DefaultRecursionLimit = 100;
}

// Forward-only protobuf wire reader over a non-owning const buffer. Zero-copy for bytes/sub-message spans.
//
// Nesting is bounded: every reader carries a recursion budget (UE::Proto::DefaultRecursionLimit for a
// top-level reader). ReadMessage hands the sub-reader the remaining budget minus one and fails (sticky
// error) when none is left; SkipField(StartGroup) spends from the same budget while it skips a group.
// Generated MergeFrom code reads every sub-message through ReadMessage, so it honors the limit.
class FProtoReader
{
public:
	PROTOCORE_API FProtoReader();
	PROTOCORE_API FProtoReader(const uint8* InData, int32 InNum);
	explicit PROTOCORE_API FProtoReader(TArrayView<const uint8> InData);

	PROTOCORE_API bool IsAtEnd() const;
	PROTOCORE_API int32 NumRemaining() const;
	PROTOCORE_API bool HasError() const;                 // sticky: set on any malformed read/overrun

	// Remaining nesting budget (sub-messages + groups) for this reader.
	PROTOCORE_API int32 GetRecursionBudget() const;

	// Tag. Returns false at clean end-of-buffer; sets error on truncation, a tag wider than 32 bits,
	// or field number 0.
	PROTOCORE_API bool ReadTag(uint32& OutTag);

	// --- primitives ---
	PROTOCORE_API bool ReadVarint32(uint32& OutValue);
	PROTOCORE_API bool ReadVarint64(uint64& OutValue);
	PROTOCORE_API bool ReadZigZag32(int32& OutValue);
	PROTOCORE_API bool ReadZigZag64(int64& OutValue);
	PROTOCORE_API bool ReadFixed32(uint32& OutValue);
	PROTOCORE_API bool ReadFixed64(uint64& OutValue);
	PROTOCORE_API bool ReadFloat(float& OutValue);
	PROTOCORE_API bool ReadDouble(double& OutValue);
	PROTOCORE_API bool ReadBool(bool& OutValue);

	// --- length-delimited ---
	PROTOCORE_API bool ReadString(FString& OutValue);                 // UTF-8 -> FString
	PROTOCORE_API bool ReadBytes(TArray<uint8>& OutValue);            // copies
	PROTOCORE_API bool ReadLengthDelimited(TArrayView<const uint8>& OutView); // zero-copy view into buffer

	// Sub-message: reads length prefix, returns a sub-reader bounded to the message payload, and advances past it.
	// The sub-reader gets this reader's recursion budget minus one; fails (and sets error) when it is exhausted.
	PROTOCORE_API bool ReadMessage(FProtoReader& OutSubReader);

	// Skip the value for a field of the given wire type (for unknown fields). Handles groups: call it right
	// after ReadTag returned the StartGroup tag; the matching EndGroup must carry the same field number.
	PROTOCORE_API bool SkipField(EProtoWireType WireType);

	// Packed repeated: returns a sub-reader over the packed payload (length-delimited block). The packed
	// reader keeps this reader's recursion budget (a packed block holds scalars, not a nested message).
	PROTOCORE_API bool ReadPackedArray(FProtoReader& OutPackedReader);

private:
	const uint8* Data;
	int32 Size;
	int32 Pos;
	int32 RecursionBudget;
	uint32 LastTag;
	bool bError;
};
