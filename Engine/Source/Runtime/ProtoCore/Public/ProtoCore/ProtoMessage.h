// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ProtoCore/ProtoWriter.h"
#include "ProtoCore/ProtoReader.h"
#include "ProtoCore/ProtoMap.h"

// Base interface for all generated message structs. Non-UObject. No virtual field access - only (de)serialization.
// Unknown fields are discarded on parse (differs from libprotobuf).
class FProtoMessage
{
public:
	virtual ~FProtoMessage() = default;

	// Append this message's fields (NOT length-prefixed) to Writer. FProtoWriter has no error state, so generated
	// implementations currently always return true (bool kept for API stability).
	virtual bool SerializeTo(FProtoWriter& Writer) const = 0;

	// Merge wire data from Reader into this message until Reader end-of-buffer. Returns false on malformed input.
	// Named MergeFrom (semantics: merges into existing state, like protobuf). DeserializeFrom is a non-virtual alias below.
	virtual bool MergeFrom(FProtoReader& Reader) = 0;

	// Exact serialized byte length of the fields (NOT including any outer length prefix).
	virtual int32 GetSerializedSize() const = 0;

	// --- non-virtual conveniences (implemented once in ProtoMessage.cpp) ---
	PROTOCORE_API bool SerializeToArray(TArray<uint8>& OutBytes) const;       // clears+reserves OutBytes, then SerializeTo
	PROTOCORE_API bool ParseFromArray(TArrayView<const uint8> InBytes);       // MERGES into existing state (no Clear); call on a default-constructed message
	FORCEINLINE bool DeserializeFrom(FProtoReader& Reader) { return MergeFrom(Reader); } // plan-doc alias
};

// Out-of-line so generated headers need not see FProtoMessage when calling WriteMessageField with a message.
template <typename TMessage>
void WriteProtoMessageField(FProtoWriter& Writer, int32 FieldNumber, const TMessage& Message)
{
	Writer.WriteTag(FieldNumber, EProtoWireType::LengthDelimited);
	Writer.WriteVarint32(static_cast<uint32>(Message.GetSerializedSize()));
	Message.SerializeTo(Writer);
}

// === GENERATED_PROTO_BODY macro ===
// Placed in every generated struct body. Declares only the three virtual overrides; the
// non-virtual conveniences are inherited from FProtoMessage.
// Parameters are unnamed so a proto field named "writer" or "reader" (member Writer / Reader) cannot be shadowed.
#define GENERATED_PROTO_BODY() \
	public: \
		virtual bool SerializeTo(FProtoWriter&) const override; \
		virtual bool MergeFrom(FProtoReader&) override; \
		virtual int32 GetSerializedSize() const override;
