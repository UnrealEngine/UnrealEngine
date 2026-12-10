// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Wire-compatibility tests for ProtoCore.
//
// These tests validate ProtoCore's hand-rolled wire codec (FProtoWriter /
// FProtoReader, exercised through hand-written FProtoMessage subclasses that
// mirror specific protobuf message layouts) against GOLDEN byte vectors.
//
// The golden vectors are the canonical wire encodings produced by the REFERENCE
// protobuf implementation. They are generated offline with `protoc --encode`
// (libprotoc 30.0) and baked in below, so the test never has to #include stock
// libprotobuf headers (which drag in <windows.h>-conflicting identifiers, STL and
// abseil) — exactly the macro/STL friction ProtoCore exists to eliminate. The
// exact protoc invocations used to (re)generate each vector are noted next to it.
//
// For each mirrored message we assert:
//   (a) byte-for-byte equality   : ProtoCore-encode(msg) == golden
//   (b) golden -> ProtoCore decode : ProtoCore.ParseFromArray(golden) ok + equal
// (map fields with >1 entry skip (a): on-the-wire entry order is unspecified, so
//  those are validated by decode + a pure ProtoCore round-trip instead.)
//
// Plus pure intra-ProtoCore round-trips that cover every field kind in the frozen
// field/wire mapping (scalars, zigzag, fixed, string, bytes, enum, presence
// sub-message, packed/unpacked/message repeated, map, optional, oneof, nested).

#include "CoreMinimal.h"
#include "TestHarness.h"
#include "Misc/TVariant.h" // oneof mirrors below store their value in a TVariant

#include "ProtoCore/ProtoWireType.h"
#include "ProtoCore/ProtoWriter.h"
#include "ProtoCore/ProtoReader.h"
#include "ProtoCore/ProtoMessage.h"

#include <catch2/catch_test_macros.hpp>

namespace
{
	// ---- small helpers ------------------------------------------------------

	// Serialize a ProtoCore message to a TArray<uint8>.
	TArray<uint8> Encode(const FProtoMessage& Message)
	{
		TArray<uint8> Bytes;
		const bool bOk = Message.SerializeToArray(Bytes);
		REQUIRE(bOk);
		// GetSerializedSize MUST exactly equal what SerializeTo emitted.
		CHECK(Bytes.Num() == Message.GetSerializedSize());
		return Bytes;
	}

	// Wrap a static golden byte array as a TArray<uint8> for comparison/parsing.
	template <int N>
	TArray<uint8> AsArray(const uint8 (&In)[N])
	{
		TArray<uint8> A;
		A.Append(In, N);
		return A;
	}

	// ---- ProtoCore mirrors of reference message types -----------------------
	//
	// These are written exactly as protoc-gen-ue would emit them (per the frozen
	// generated-code shape), so they double as a hand-verification of that shape.

	// google.protobuf.Timestamp { int64 seconds = 1; int32 nanos = 2; }
	// (google.protobuf.Duration has the identical wire layout, reused below.)
	struct FTestTimestamp final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_Seconds = 1;
		static constexpr int32 FieldNumber_Nanos   = 2;
		int64 Seconds = 0;
		int32 Nanos   = 0;
	};

	bool FTestTimestamp::SerializeTo(FProtoWriter& W) const
	{
		if (Seconds != 0) { W.WriteInt64Field(FieldNumber_Seconds, Seconds); }
		if (Nanos != 0)   { W.WriteInt32Field(FieldNumber_Nanos, Nanos); }
		return true;
	}
	int32 FTestTimestamp::GetSerializedSize() const
	{
		int32 Size = 0;
		// int32/int64 sign-extend to a 64-bit varint to match FProtoWriter exactly
		// (negative values -> 10 bytes). Casting through int64 preserves the sign.
		if (Seconds != 0) { Size += UE::Proto::TagSize(FieldNumber_Seconds) + UE::Proto::VarintSize(static_cast<uint64>(Seconds)); }
		if (Nanos != 0)   { Size += UE::Proto::TagSize(FieldNumber_Nanos) + UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(Nanos))); }
		return Size;
	}
	bool FTestTimestamp::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_Seconds: { uint64 V; if (!R.ReadVarint64(V)) return false; Seconds = static_cast<int64>(V); break; }
			case FieldNumber_Nanos:   { uint32 V; if (!R.ReadVarint32(V)) return false; Nanos = static_cast<int32>(V); break; }
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	// google.protobuf.FieldMask { repeated string paths = 1; }
	struct FTestFieldMask final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_Paths = 1;
		TArray<FString> Paths;
	};

	bool FTestFieldMask::SerializeTo(FProtoWriter& W) const
	{
		for (const FString& P : Paths) { W.WriteStringField(FieldNumber_Paths, P); }
		return true;
	}
	int32 FTestFieldMask::GetSerializedSize() const
	{
		int32 Size = 0;
		for (const FString& P : Paths)
		{
			const int32 Len = FTCHARToUTF8(*P).Length();
			Size += UE::Proto::TagSize(FieldNumber_Paths) + UE::Proto::VarintSize(static_cast<uint64>(Len)) + Len;
		}
		return Size;
	}
	bool FTestFieldMask::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_Paths: { FString S; if (!R.ReadString(S)) return false; Paths.Add(MoveTemp(S)); break; }
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	// google.protobuf.DoubleValue { double value = 1; }  -> exercises Fixed64.
	struct FTestDoubleValue final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_Value = 1;
		double Value = 0.0;
	};

	bool FTestDoubleValue::SerializeTo(FProtoWriter& W) const
	{
		if (Value != 0.0) { W.WriteDoubleField(FieldNumber_Value, Value); }
		return true;
	}
	int32 FTestDoubleValue::GetSerializedSize() const
	{
		int32 Size = 0;
		if (Value != 0.0) { Size += UE::Proto::TagSize(FieldNumber_Value) + 8; }
		return Size;
	}
	bool FTestDoubleValue::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_Value: { if (!R.ReadDouble(Value)) return false; break; }
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	// message PackedI32 { repeated int32 vals = 1; }  -> packed repeated, proto3
	// default. Crucially exercises NEGATIVE packed int32, which must sign-extend
	// to a 10-byte varint (matching protoc), not zero-extend to 5 bytes.
	struct FTestPackedI32 final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_Vals = 1;
		TArray<int32> Vals;
	};

	bool FTestPackedI32::SerializeTo(FProtoWriter& W) const
	{
		if (Vals.Num() > 0)
		{
			int32 PayloadSize = 0;
			for (int32 V : Vals) { PayloadSize += UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(V))); }
			W.WriteTag(FieldNumber_Vals, EProtoWireType::LengthDelimited);
			W.WriteVarint32(static_cast<uint32>(PayloadSize));
			for (int32 V : Vals) { W.WriteVarint64(static_cast<uint64>(static_cast<int64>(V))); }
		}
		return true;
	}
	int32 FTestPackedI32::GetSerializedSize() const
	{
		if (Vals.Num() == 0) { return 0; }
		int32 PayloadSize = 0;
		for (int32 V : Vals) { PayloadSize += UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(V))); }
		return UE::Proto::TagSize(FieldNumber_Vals) + UE::Proto::VarintSize(static_cast<uint64>(PayloadSize)) + PayloadSize;
	}
	bool FTestPackedI32::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_Vals:
				if (UE::Proto::TagWireType(Tag) == EProtoWireType::LengthDelimited)
				{
					FProtoReader P; if (!R.ReadPackedArray(P)) return false;
					uint64 V; while (!P.IsAtEnd()) { if (!P.ReadVarint64(V)) return false; Vals.Add(static_cast<int32>(static_cast<int64>(V))); }
				}
				else { uint64 V; if (!R.ReadVarint64(V)) return false; Vals.Add(static_cast<int32>(static_cast<int64>(V))); }
				break;
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	// message ZZ { sint32 s = 1; E e = 2; }  -> zigzag + enum varint.
	enum class ETestE : uint8 { Z = 0, R = 1, G = 2 };
	struct FTestZZ final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_S = 1;
		static constexpr int32 FieldNumber_E = 2;
		int32  S = 0;
		ETestE E = ETestE::Z;
	};

	bool FTestZZ::SerializeTo(FProtoWriter& W) const
	{
		if (S != 0) { W.WriteSInt32Field(FieldNumber_S, S); }
		if (E != ETestE::Z) { W.WriteEnumField(FieldNumber_E, static_cast<int32>(E)); }
		return true;
	}
	int32 FTestZZ::GetSerializedSize() const
	{
		int32 Size = 0;
		if (S != 0) { Size += UE::Proto::TagSize(FieldNumber_S) + UE::Proto::VarintSize(static_cast<uint64>(UE::Proto::ZigZagEncode32(S))); }
		if (E != ETestE::Z) { Size += UE::Proto::TagSize(FieldNumber_E) + UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(static_cast<int32>(E)))); }
		return Size;
	}
	bool FTestZZ::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_S: { if (!R.ReadZigZag32(S)) return false; break; }
			case FieldNumber_E: { uint32 V; if (!R.ReadVarint32(V)) return false; E = static_cast<ETestE>(V); break; }
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	// message M { Color c = 1; sint32 s = 2; }  with a NEGATIVE enum value.
	// Proto enums are int32 and may be negative; a negative enum must encode like a
	// negative int32 (sign-extended to a 10-byte varint). NOTE: protoc-gen-ue emits
	// enums as `enum class : uint8`, which cannot hold negative values, so this mirror
	// stores the enum as a raw int32 to exercise the FProtoWriter::WriteEnumField codec
	// path directly (the uint8 generated-type limitation is tracked separately).
	struct FTestNegEnum final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_C = 1; // enum, stored as int32
		static constexpr int32 FieldNumber_S = 2; // sint32
		int32 C = 0;
		int32 S = 0;
	};

	bool FTestNegEnum::SerializeTo(FProtoWriter& W) const
	{
		if (C != 0) { W.WriteEnumField(FieldNumber_C, C); }
		if (S != 0) { W.WriteSInt32Field(FieldNumber_S, S); }
		return true;
	}
	int32 FTestNegEnum::GetSerializedSize() const
	{
		int32 Size = 0;
		if (C != 0) { Size += UE::Proto::TagSize(FieldNumber_C) + UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(C))); }
		if (S != 0) { Size += UE::Proto::TagSize(FieldNumber_S) + UE::Proto::VarintSize(static_cast<uint64>(UE::Proto::ZigZagEncode32(S))); }
		return Size;
	}
	bool FTestNegEnum::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_C: { uint64 V; if (!R.ReadVarint64(V)) return false; C = static_cast<int32>(static_cast<int64>(V)); break; }
			case FieldNumber_S: { if (!R.ReadZigZag32(S)) return false; break; }
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	// ProtoCore mirror of a minimal google.protobuf.Value carrying a number or a
	// string (the two oneof arms we drive), used by the Struct map test below.
	struct FTestValue final : public FProtoMessage
	{
		static constexpr int32 FieldNumber_NumberValue = 2; // double
		static constexpr int32 FieldNumber_StringValue = 3; // string
		TVariant<FEmptyVariantState, double, FString> Kind;

		virtual bool SerializeTo(FProtoWriter& W) const override
		{
			switch (Kind.GetIndex())
			{
			case 1: W.WriteDoubleField(FieldNumber_NumberValue, Kind.Get<double>()); break;
			case 2: W.WriteStringField(FieldNumber_StringValue, Kind.Get<FString>()); break;
			default: break;
			}
			return true;
		}
		virtual int32 GetSerializedSize() const override
		{
			switch (Kind.GetIndex())
			{
			case 1: return UE::Proto::TagSize(FieldNumber_NumberValue) + 8;
			case 2:
			{
				const int32 Len = FTCHARToUTF8(*Kind.Get<FString>()).Length();
				return UE::Proto::TagSize(FieldNumber_StringValue) + UE::Proto::VarintSize(static_cast<uint64>(Len)) + Len;
			}
			default: return 0;
			}
		}
		virtual bool MergeFrom(FProtoReader& R) override
		{
			uint32 Tag;
			while (R.ReadTag(Tag))
			{
				switch (UE::Proto::TagFieldNumber(Tag))
				{
				case FieldNumber_NumberValue: { double V; if (!R.ReadDouble(V)) return false; Kind.Set<double>(V); break; }
				case FieldNumber_StringValue: { FString S; if (!R.ReadString(S)) return false; Kind.Set<FString>(MoveTemp(S)); break; }
				default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
				}
			}
			return !R.HasError();
		}
	};

	// ProtoCore mirror of google.protobuf.Struct { map<string, Value> fields = 1; }.
	struct FTestStruct final : public FProtoMessage
	{
		static constexpr int32 FieldNumber_Fields = 1;
		TMap<FString, FTestValue> Fields;

		virtual bool SerializeTo(FProtoWriter& W) const override
		{
			// Emit map entries in sorted-key order for deterministic output.
			TArray<FString> Keys;
			Fields.GetKeys(Keys);
			Keys.Sort();
			for (const FString& Key : Keys)
			{
				const FTestValue& Val = Fields[Key];
				const int32 KeyLen = FTCHARToUTF8(*Key).Length();
				int32 EntrySize = 0;
				if (!Key.IsEmpty())
				{
					EntrySize += UE::Proto::TagSize(1) + UE::Proto::VarintSize(static_cast<uint64>(KeyLen)) + KeyLen;
				}
				const int32 ValSize = Val.GetSerializedSize();
				if (ValSize > 0)
				{
					EntrySize += UE::Proto::TagSize(2) + UE::Proto::VarintSize(static_cast<uint64>(ValSize)) + ValSize;
				}
				W.WriteTag(FieldNumber_Fields, EProtoWireType::LengthDelimited);
				W.WriteVarint32(static_cast<uint32>(EntrySize));
				if (!Key.IsEmpty())
				{
					W.WriteStringField(1, Key);
				}
				if (ValSize > 0)
				{
					WriteProtoMessageField(W, 2, Val);
				}
			}
			return true;
		}
		virtual int32 GetSerializedSize() const override
		{
			TArray<uint8> Tmp;
			FProtoWriter W(Tmp);
			SerializeTo(W);
			return Tmp.Num();
		}
		virtual bool MergeFrom(FProtoReader& R) override
		{
			uint32 Tag;
			while (R.ReadTag(Tag))
			{
				switch (UE::Proto::TagFieldNumber(Tag))
				{
				case FieldNumber_Fields:
				{
					FProtoReader Sub;
					if (!R.ReadMessage(Sub)) return false;
					FString Key;
					FTestValue Val;
					uint32 ET;
					while (Sub.ReadTag(ET))
					{
						switch (UE::Proto::TagFieldNumber(ET))
						{
						case 1: if (!Sub.ReadString(Key)) return false; break;
						case 2: { FProtoReader VSub; if (!Sub.ReadMessage(VSub)) return false; if (!Val.MergeFrom(VSub)) return false; break; }
						default: if (!Sub.SkipField(UE::Proto::TagWireType(ET))) return false; break;
						}
					}
					if (Sub.HasError()) return false;
					Fields.Add(MoveTemp(Key), MoveTemp(Val));
					break;
				}
				default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
				}
			}
			return !R.HasError();
		}
	};
}

// ============================================================================
//  Golden-vector wire compatibility (canonical encodings from protoc 30.0).
// ============================================================================

TEST_CASE("ProtoCore::WireCompat::Timestamp matches protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=google.protobuf.Timestamp  ("seconds: -1234567890123  nanos: 999999999")
	// Negative int64 (sign-extended to a 10-byte varint) + a large positive int32.
	static const uint8 Golden[] = {
		0x08, 0xb5, 0xf6, 0x93, 0xf0, 0x88, 0xdc, 0xff, 0xff, 0xff, 0x01, // seconds
		0x10, 0xff, 0x93, 0xeb, 0xdc, 0x03,                               // nanos
	};

	FTestTimestamp Ue;
	Ue.Seconds = -1234567890123LL;
	Ue.Nanos   = 999999999;

	CHECK(Encode(Ue) == AsArray(Golden)); // (a) byte-exact

	FTestTimestamp Out;                    // (b) decode golden
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	CHECK(Out.Seconds == Ue.Seconds);
	CHECK(Out.Nanos == Ue.Nanos);
}

TEST_CASE("ProtoCore::WireCompat::Duration matches protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=google.protobuf.Duration  ("seconds: 42  nanos: -7")
	// nanos = -7 validates a NEGATIVE int32 sign-extending to a 10-byte varint.
	static const uint8 Golden[] = {
		0x08, 0x2a,                                                       // seconds = 42
		0x10, 0xf9, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, // nanos = -7
	};

	FTestTimestamp Ue; // identical wire layout to Duration
	Ue.Seconds = 42;
	Ue.Nanos   = -7;

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestTimestamp Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	CHECK(Out.Seconds == 42);
	CHECK(Out.Nanos == -7);
}

TEST_CASE("ProtoCore::WireCompat::FieldMask repeated string matches protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=google.protobuf.FieldMask
	//   paths: "user.display_name"  paths: "user.email"  paths: ""  paths: "nested.field.path"
	// The empty element is still emitted (repeated has no default omission).
	static const uint8 Golden[] = {
		0x0a, 0x11, 0x75, 0x73, 0x65, 0x72, 0x2e, 0x64, 0x69, 0x73, 0x70, 0x6c, 0x61, 0x79, 0x5f, 0x6e, 0x61, 0x6d, 0x65,
		0x0a, 0x0a, 0x75, 0x73, 0x65, 0x72, 0x2e, 0x65, 0x6d, 0x61, 0x69, 0x6c,
		0x0a, 0x00,
		0x0a, 0x11, 0x6e, 0x65, 0x73, 0x74, 0x65, 0x64, 0x2e, 0x66, 0x69, 0x65, 0x6c, 0x64, 0x2e, 0x70, 0x61, 0x74, 0x68,
	};

	FTestFieldMask Ue;
	Ue.Paths.Add(TEXT("user.display_name"));
	Ue.Paths.Add(TEXT("user.email"));
	Ue.Paths.Add(TEXT(""));
	Ue.Paths.Add(TEXT("nested.field.path"));

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestFieldMask Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	REQUIRE(Out.Paths.Num() == Ue.Paths.Num());
	for (int32 i = 0; i < Ue.Paths.Num(); ++i)
	{
		CHECK(Out.Paths[i] == Ue.Paths[i]);
	}
}

TEST_CASE("ProtoCore::WireCompat::DoubleValue fixed64 matches protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=google.protobuf.DoubleValue  ("value: -3.14159265358979")
	// Validates little-endian IEEE-754 fixed64 byte order.
	static const uint8 Golden[] = {
		0x09, 0x11, 0x2d, 0x44, 0x54, 0xfb, 0x21, 0x09, 0xc0,
	};

	FTestDoubleValue Ue;
	Ue.Value = -3.14159265358979;

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestDoubleValue Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	CHECK(Out.Value == Ue.Value);
}

TEST_CASE("ProtoCore::WireCompat::PackedInt32 sign-extends like protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=PackedI32  ("vals: 1  vals: -2  vals: 300  vals: -70000")
	// where  message PackedI32 { repeated int32 vals = 1; }
	// Negative packed int32 MUST sign-extend (10-byte varint); zero-extension
	// (5 bytes) would diverge from this golden and from every other decoder.
	static const uint8 Golden[] = {
		0x0a, 0x17,                                                       // field 1, length 23
		0x01,                                                             // 1
		0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01,       // -2
		0xac, 0x02,                                                       // 300
		0x90, 0xdd, 0xfb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01,       // -70000
	};

	FTestPackedI32 Ue;
	Ue.Vals = { 1, -2, 300, -70000 };

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestPackedI32 Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	CHECK(Out.Vals == Ue.Vals);
}

TEST_CASE("ProtoCore::WireCompat::SInt32AndEnum match protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=ZZ  ("s: -12345  e: G")  where
	//   enum E { Z=0; R=1; G=2; }  message ZZ { sint32 s = 1; E e = 2; }
	// sint32 -12345 -> zigzag 24689 -> varint f1 c0 01 ; enum G(2) -> 10 02.
	static const uint8 Golden[] = {
		0x08, 0xf1, 0xc0, 0x01, // s (zigzag)
		0x10, 0x02,             // e = G
	};

	FTestZZ Ue;
	Ue.S = -12345;
	Ue.E = ETestE::G;

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestZZ Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	CHECK(Out.S == -12345);
	CHECK(Out.E == ETestE::G);
}

TEST_CASE("ProtoCore::WireCompat::NegativeEnum sign-extends like protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=M  ("c: -3  s: 7")  where
	//   enum Color { Z=0; R=1; G=2; }  message M { Color c = 1; sint32 s = 2; }
	// c = -3 is a NEGATIVE enum -> encodes exactly like a negative int32 (10-byte
	// sign-extended varint). s = 7 -> zigzag 14.
	static const uint8 Golden[] = {
		0x08, 0xfd, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, // c = -3
		0x10, 0x0e,                                                       // s = 7 (zigzag)
	};

	FTestNegEnum Ue;
	Ue.C = -3;
	Ue.S = 7;

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestNegEnum Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	CHECK(Out.C == -3);
	CHECK(Out.S == 7);
}

TEST_CASE("ProtoCore::WireCompat::Struct single-entry map matches protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=google.protobuf.Struct
	//   fields { key: "k" value { number_value: 1.5 } }
	// Single entry -> deterministic byte order, so byte-exact is valid here.
	static const uint8 Golden[] = {
		0x0a, 0x0e,                                                       // field 1 (entry), len 14
		0x0a, 0x01, 0x6b,                                                 // key = "k"
		0x12, 0x09,                                                       // value (Value), len 9
		0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf8, 0x3f,            // number_value = 1.5 (fixed64)
	};

	FTestStruct Ue;
	{
		FTestValue V; V.Kind.Set<double>(1.5);
		Ue.Fields.Add(TEXT("k"), MoveTemp(V));
	}

	CHECK(Encode(Ue) == AsArray(Golden));

	FTestStruct Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	REQUIRE(Out.Fields.Contains(TEXT("k")));
	CHECK(Out.Fields[TEXT("k")].Kind.GetIndex() == 1);
	CHECK(Out.Fields[TEXT("k")].Kind.Get<double>() == 1.5);
}

TEST_CASE("ProtoCore::WireCompat::Struct map+oneof decodes protoc golden", "[ProtoCore][WireCompat][MustPass]")
{
	// protoc --encode=google.protobuf.Struct
	//   fields { key: "alpha" value { number_value: 2.5 } }
	//   fields { key: "beta"  value { string_value: "hello" } }
	// >1 entry: wire entry order is unspecified, so we validate by DECODING the
	// golden (not byte-exact) plus a pure ProtoCore round-trip.
	static const uint8 Golden[] = {
		0x0a, 0x12, 0x0a, 0x05, 0x61, 0x6c, 0x70, 0x68, 0x61, 0x12, 0x09, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x40,
		0x0a, 0x0f, 0x0a, 0x04, 0x62, 0x65, 0x74, 0x61, 0x12, 0x07, 0x1a, 0x05, 0x68, 0x65, 0x6c, 0x6c, 0x6f,
	};

	// (b) decode golden produced by protoc.
	FTestStruct Out;
	REQUIRE(Out.ParseFromArray(AsArray(Golden)));
	REQUIRE(Out.Fields.Num() == 2);
	REQUIRE(Out.Fields.Contains(TEXT("alpha")));
	REQUIRE(Out.Fields.Contains(TEXT("beta")));
	CHECK(Out.Fields[TEXT("alpha")].Kind.GetIndex() == 1);
	CHECK(Out.Fields[TEXT("alpha")].Kind.Get<double>() == 2.5);
	CHECK(Out.Fields[TEXT("beta")].Kind.GetIndex() == 2);
	CHECK(Out.Fields[TEXT("beta")].Kind.Get<FString>() == FString(TEXT("hello")));

	// Pure ProtoCore round-trip of the same logical content.
	FTestStruct In;
	{
		FTestValue VNum; VNum.Kind.Set<double>(2.5);
		FTestValue VStr; VStr.Kind.Set<FString>(TEXT("hello"));
		In.Fields.Add(TEXT("alpha"), MoveTemp(VNum));
		In.Fields.Add(TEXT("beta"), MoveTemp(VStr));
	}
	FTestStruct RoundTrip;
	REQUIRE(RoundTrip.ParseFromArray(Encode(In)));
	CHECK(RoundTrip.Fields.Num() == 2);
	CHECK(RoundTrip.Fields[TEXT("alpha")].Kind.Get<double>() == 2.5);
	CHECK(RoundTrip.Fields[TEXT("beta")].Kind.Get<FString>() == FString(TEXT("hello")));
}

// ============================================================================
//  Pure ProtoCore round-trips: every field kind in the frozen mapping.
// ============================================================================

namespace
{
	// Nested message (verifies mangled-name style FOuter_Inner usage pattern).
	struct FRtInner final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()
		static constexpr int32 FieldNumber_Id = 1;
		int32 Id = 0;
	};

	bool FRtInner::SerializeTo(FProtoWriter& W) const
	{
		if (Id != 0) { W.WriteInt32Field(FieldNumber_Id, Id); }
		return true;
	}
	int32 FRtInner::GetSerializedSize() const
	{
		int32 Size = 0;
		if (Id != 0) { Size += UE::Proto::TagSize(FieldNumber_Id) + UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(Id))); }
		return Size;
	}
	bool FRtInner::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			switch (UE::Proto::TagFieldNumber(Tag))
			{
			case FieldNumber_Id: { uint32 V; if (!R.ReadVarint32(V)) return false; Id = static_cast<int32>(V); break; }
			default: if (!R.SkipField(UE::Proto::TagWireType(Tag))) return false; break;
			}
		}
		return !R.HasError();
	}

	enum class ERtColor : uint8 { ColorUnspecified = 0, Red = 1, Green = 2 };

	// A faithful copy of the frozen FSample worked example (every field kind).
	struct FRtSample final : public FProtoMessage
	{
		GENERATED_PROTO_BODY()

		static constexpr int32 FieldNumber_AInt32   = 1;
		static constexpr int32 FieldNumber_BInt64   = 2;
		static constexpr int32 FieldNumber_CUint32  = 3;
		static constexpr int32 FieldNumber_DSint32  = 4;
		static constexpr int32 FieldNumber_EFixed32 = 5;
		static constexpr int32 FieldNumber_FFloat   = 6;
		static constexpr int32 FieldNumber_GDouble  = 7;
		static constexpr int32 FieldNumber_HBool    = 8;
		static constexpr int32 FieldNumber_IString  = 9;
		static constexpr int32 FieldNumber_JBytes   = 10;
		static constexpr int32 FieldNumber_KColor   = 11;
		static constexpr int32 FieldNumber_LInner   = 12;
		static constexpr int32 FieldNumber_MPacked  = 13;
		static constexpr int32 FieldNumber_NStrings = 14;
		static constexpr int32 FieldNumber_OInners  = 15;
		static constexpr int32 FieldNumber_PMap     = 16;
		static constexpr int32 FieldNumber_QOpt     = 17;
		static constexpr int32 FieldNumber_RA       = 18;
		static constexpr int32 FieldNumber_RB       = 19;

		int32   AInt32   = 0;
		int64   BInt64   = 0;
		uint32  CUint32  = 0;
		int32   DSint32  = 0;
		uint32  EFixed32 = 0;
		float   FFloat   = 0.f;
		double  GDouble  = 0.0;
		bool    HBool    = false;
		FString IString;
		TArray<uint8> JBytes;
		ERtColor KColor  = ERtColor::ColorUnspecified;
		TOptional<FRtInner> LInner;
		TArray<int32>   MPacked;
		TArray<FString> NStrings;
		TArray<FRtInner> OInners;
		TMap<FString, int32> PMap;
		TOptional<int32> QOpt;
		enum class EWhichCase : uint8 { NotSet = 0, RA = 18, RB = 19 };
		TVariant<FEmptyVariantState, FString, int32> Which;
	};

	bool FRtSample::SerializeTo(FProtoWriter& W) const
	{
		if (AInt32 != 0)   W.WriteInt32Field(FieldNumber_AInt32, AInt32);
		if (BInt64 != 0)   W.WriteInt64Field(FieldNumber_BInt64, BInt64);
		if (CUint32 != 0)  W.WriteUInt32Field(FieldNumber_CUint32, CUint32);
		if (DSint32 != 0)  W.WriteSInt32Field(FieldNumber_DSint32, DSint32);
		if (EFixed32 != 0) W.WriteFixed32Field(FieldNumber_EFixed32, EFixed32);
		if (FFloat != 0.f) W.WriteFloatField(FieldNumber_FFloat, FFloat);
		if (GDouble != 0.0) W.WriteDoubleField(FieldNumber_GDouble, GDouble);
		if (HBool)         W.WriteBoolField(FieldNumber_HBool, HBool);
		if (!IString.IsEmpty()) W.WriteStringField(FieldNumber_IString, IString);
		if (JBytes.Num() > 0) W.WriteBytesField(FieldNumber_JBytes, JBytes);
		if (KColor != ERtColor::ColorUnspecified) W.WriteEnumField(FieldNumber_KColor, static_cast<int32>(KColor));
		if (LInner.IsSet()) WriteProtoMessageField(W, FieldNumber_LInner, LInner.GetValue());

		if (MPacked.Num() > 0)
		{
			// Packed int32 sign-extends negatives to a 10-byte varint (matches protoc
			// and the protoc-gen-ue generated code).
			int32 PayloadSize = 0;
			for (int32 V : MPacked) PayloadSize += UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(V)));
			W.WriteTag(FieldNumber_MPacked, EProtoWireType::LengthDelimited);
			W.WriteVarint32(static_cast<uint32>(PayloadSize));
			for (int32 V : MPacked) W.WriteVarint64(static_cast<uint64>(static_cast<int64>(V)));
		}

		for (const FString& S : NStrings) W.WriteStringField(FieldNumber_NStrings, S);
		for (const FRtInner& E : OInners) WriteProtoMessageField(W, FieldNumber_OInners, E);

		{
			TArray<FString> Keys;
			PMap.GetKeys(Keys);
			Keys.Sort();
			for (const FString& Key : Keys)
			{
				const int32 Value = PMap[Key];
				const int32 KeyLen = FTCHARToUTF8(*Key).Length();
				int32 EntrySize = 0;
				if (!Key.IsEmpty()) EntrySize += UE::Proto::TagSize(1) + UE::Proto::VarintSize(static_cast<uint64>(KeyLen)) + KeyLen;
				if (Value != 0)     EntrySize += UE::Proto::TagSize(2) + UE::Proto::VarintSize(static_cast<uint64>(static_cast<int64>(Value)));
				W.WriteTag(FieldNumber_PMap, EProtoWireType::LengthDelimited);
				W.WriteVarint32(static_cast<uint32>(EntrySize));
				if (!Key.IsEmpty()) W.WriteStringField(1, Key);
				if (Value != 0)     W.WriteInt32Field(2, Value);
			}
		}

		if (QOpt.IsSet()) W.WriteInt32Field(FieldNumber_QOpt, QOpt.GetValue());

		switch (Which.GetIndex())
		{
		case 1: W.WriteStringField(FieldNumber_RA, Which.Get<FString>()); break;
		case 2: W.WriteInt32Field(FieldNumber_RB, Which.Get<int32>()); break;
		default: break;
		}
		return true;
	}

	int32 FRtSample::GetSerializedSize() const
	{
		// Mirror SerializeTo by re-serializing into a scratch buffer. (Generated
		// code computes the sum analytically; for the test, exact equality with
		// SerializeTo is what matters and this guarantees it.)
		TArray<uint8> Tmp;
		FProtoWriter W(Tmp);
		SerializeTo(W);
		return Tmp.Num();
	}

	bool FRtSample::MergeFrom(FProtoReader& R)
	{
		uint32 Tag;
		while (R.ReadTag(Tag))
		{
			const int32 Fn = UE::Proto::TagFieldNumber(Tag);
			const EProtoWireType Wt = UE::Proto::TagWireType(Tag);
			switch (Fn)
			{
			case FieldNumber_AInt32:   { uint32 V; if (!R.ReadVarint32(V)) return false; AInt32 = static_cast<int32>(V); break; }
			case FieldNumber_BInt64:   { uint64 V; if (!R.ReadVarint64(V)) return false; BInt64 = static_cast<int64>(V); break; }
			case FieldNumber_CUint32:  { if (!R.ReadVarint32(CUint32)) return false; break; }
			case FieldNumber_DSint32:  { if (!R.ReadZigZag32(DSint32)) return false; break; }
			case FieldNumber_EFixed32: { if (!R.ReadFixed32(EFixed32)) return false; break; }
			case FieldNumber_FFloat:   { if (!R.ReadFloat(FFloat)) return false; break; }
			case FieldNumber_GDouble:  { if (!R.ReadDouble(GDouble)) return false; break; }
			case FieldNumber_HBool:    { if (!R.ReadBool(HBool)) return false; break; }
			case FieldNumber_IString:  { if (!R.ReadString(IString)) return false; break; }
			case FieldNumber_JBytes:   { if (!R.ReadBytes(JBytes)) return false; break; }
			case FieldNumber_KColor:   { uint32 V; if (!R.ReadVarint32(V)) return false; KColor = static_cast<ERtColor>(V); break; }
			case FieldNumber_LInner:   { FProtoReader Sub; if (!R.ReadMessage(Sub)) return false; FRtInner Tmp; if (!Tmp.MergeFrom(Sub)) return false; LInner = MoveTemp(Tmp); break; }
			case FieldNumber_MPacked:
				if (Wt == EProtoWireType::LengthDelimited)
				{
					FProtoReader P; if (!R.ReadPackedArray(P)) return false;
					uint64 V; while (!P.IsAtEnd()) { if (!P.ReadVarint64(V)) return false; MPacked.Add(static_cast<int32>(static_cast<int64>(V))); }
				}
				else { uint64 V; if (!R.ReadVarint64(V)) return false; MPacked.Add(static_cast<int32>(static_cast<int64>(V))); }
				break;
			case FieldNumber_NStrings: { FString S; if (!R.ReadString(S)) return false; NStrings.Add(MoveTemp(S)); break; }
			case FieldNumber_OInners:  { FProtoReader Sub; if (!R.ReadMessage(Sub)) return false; FRtInner E; if (!E.MergeFrom(Sub)) return false; OInners.Add(MoveTemp(E)); break; }
			case FieldNumber_PMap:
			{
				FProtoReader Sub; if (!R.ReadMessage(Sub)) return false;
				FString K; int32 Val = 0; uint32 ET;
				while (Sub.ReadTag(ET))
				{
					switch (UE::Proto::TagFieldNumber(ET))
					{
					case 1: if (!Sub.ReadString(K)) return false; break;
					case 2: { uint32 v; if (!Sub.ReadVarint32(v)) return false; Val = static_cast<int32>(v); break; }
					default: if (!Sub.SkipField(UE::Proto::TagWireType(ET))) return false; break;
					}
				}
				if (Sub.HasError()) return false;
				PMap.Add(MoveTemp(K), Val);
				break;
			}
			case FieldNumber_QOpt:     { uint32 V; if (!R.ReadVarint32(V)) return false; QOpt = static_cast<int32>(V); break; }
			case FieldNumber_RA:       { FString S; if (!R.ReadString(S)) return false; Which.Set<FString>(MoveTemp(S)); break; }
			case FieldNumber_RB:       { uint32 V; if (!R.ReadVarint32(V)) return false; Which.Set<int32>(static_cast<int32>(V)); break; }
			default: if (!R.SkipField(Wt)) return false; break;
			}
		}
		return !R.HasError();
	}
}

TEST_CASE("ProtoCore::RoundTrip::AllFieldKinds", "[ProtoCore][WireCompat][MustPass]")
{
	FRtSample In;
	In.AInt32   = -5;            // negative int32 -> 10-byte varint
	In.BInt64   = 9000000000LL;
	In.CUint32  = 4000000000u;
	In.DSint32  = -12345;        // zigzag
	In.EFixed32 = 0xDEADBEEF;
	In.FFloat   = 1.5f;
	In.GDouble  = -2.25;
	In.HBool    = true;
	In.IString  = TEXT("hello \xC3\xA9 world"); // non-ASCII -> UTF-8 round-trip
	In.JBytes   = { 0x00, 0x01, 0x02, 0xFF, 0x80 };
	In.KColor   = ERtColor::Green;
	{
		FRtInner L; L.Id = 77; In.LInner = L;
	}
	In.MPacked  = { 1, 300, 70000, 0, 5 };
	In.NStrings = { TEXT("a"), TEXT(""), TEXT("ccc") };
	{
		FRtInner E1; E1.Id = 1; FRtInner E2; E2.Id = 2;
		In.OInners = { E1, E2 };
	}
	In.PMap.Add(TEXT("k1"), 10);
	In.PMap.Add(TEXT("k2"), -20);
	In.QOpt = 0; // explicit optional set to the DEFAULT value -> MUST still be emitted.
	In.Which.Set<int32>(4242);

	TArray<uint8> Bytes;
	REQUIRE(In.SerializeToArray(Bytes));
	CHECK(Bytes.Num() == In.GetSerializedSize());

	FRtSample Out;
	REQUIRE(Out.ParseFromArray(Bytes));

	CHECK(Out.AInt32 == In.AInt32);
	CHECK(Out.BInt64 == In.BInt64);
	CHECK(Out.CUint32 == In.CUint32);
	CHECK(Out.DSint32 == In.DSint32);
	CHECK(Out.EFixed32 == In.EFixed32);
	CHECK(Out.FFloat == In.FFloat);
	CHECK(Out.GDouble == In.GDouble);
	CHECK(Out.HBool == In.HBool);
	CHECK(Out.IString == In.IString);
	CHECK(Out.JBytes == In.JBytes);
	CHECK(Out.KColor == In.KColor);
	REQUIRE(Out.LInner.IsSet());
	CHECK(Out.LInner.GetValue().Id == 77);
	CHECK(Out.MPacked == In.MPacked);
	CHECK(Out.NStrings == In.NStrings);
	REQUIRE(Out.OInners.Num() == 2);
	CHECK(Out.OInners[0].Id == 1);
	CHECK(Out.OInners[1].Id == 2);
	REQUIRE(Out.PMap.Num() == 2);
	CHECK(Out.PMap[TEXT("k1")] == 10);
	CHECK(Out.PMap[TEXT("k2")] == -20);
	REQUIRE(Out.QOpt.IsSet());
	CHECK(Out.QOpt.GetValue() == 0);
	CHECK(Out.Which.GetIndex() == 2);
	CHECK(Out.Which.Get<int32>() == 4242);
}

TEST_CASE("ProtoCore::RoundTrip::EmptyMessageProducesNoBytes", "[ProtoCore][WireCompat][MustPass]")
{
	FRtSample In; // all defaults, no presence set.
	TArray<uint8> Bytes;
	REQUIRE(In.SerializeToArray(Bytes));
	CHECK(Bytes.Num() == 0);            // proto3 default omission across the board.
	CHECK(In.GetSerializedSize() == 0);

	FRtSample Out;
	REQUIRE(Out.ParseFromArray(Bytes)); // parsing empty buffer succeeds.
	CHECK_FALSE(Out.QOpt.IsSet());
	CHECK_FALSE(Out.LInner.IsSet());
	CHECK(Out.Which.GetIndex() == 0);
}

TEST_CASE("ProtoCore::RoundTrip::OneofStringBranch", "[ProtoCore][WireCompat][MustPass]")
{
	FRtSample In;
	In.Which.Set<FString>(TEXT("variant-text"));

	TArray<uint8> Bytes;
	REQUIRE(In.SerializeToArray(Bytes));

	FRtSample Out;
	REQUIRE(Out.ParseFromArray(Bytes));
	REQUIRE(Out.Which.GetIndex() == 1);
	CHECK(Out.Which.Get<FString>() == FString(TEXT("variant-text")));
}

// ============================================================================
//  Primitive-level codec checks (writer/reader without a message wrapper).
// ============================================================================

TEST_CASE("ProtoCore::Primitives::VarintSizeAndRoundTrip", "[ProtoCore][WireCompat][MustPass]")
{
	const uint64 Values[] = { 0ull, 1ull, 127ull, 128ull, 16383ull, 16384ull,
		300ull, 0x7FFFFFFFull, 0xFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull };

	for (uint64 V : Values)
	{
		TArray<uint8> Buffer;
		FProtoWriter W(Buffer);
		W.WriteVarint64(V);
		CHECK(Buffer.Num() == UE::Proto::VarintSize(V));

		FProtoReader R(Buffer);
		uint64 Out = 0;
		REQUIRE(R.ReadVarint64(Out));
		CHECK(Out == V);
		CHECK(R.IsAtEnd());
		CHECK_FALSE(R.HasError());
	}
}

TEST_CASE("ProtoCore::Primitives::ZigZagRoundTrip", "[ProtoCore][WireCompat][MustPass]")
{
	const int32 Vals32[] = { 0, -1, 1, -2, 2, MIN_int32, MAX_int32, -12345, 67890 };
	for (int32 V : Vals32)
	{
		TArray<uint8> Buffer;
		FProtoWriter W(Buffer);
		W.WriteZigZag32(V);
		FProtoReader R(Buffer);
		int32 Out = 0;
		REQUIRE(R.ReadZigZag32(Out));
		CHECK(Out == V);
	}

	const int64 Vals64[] = { 0, -1, 1, MIN_int64, MAX_int64, -9000000000LL, 9000000000LL };
	for (int64 V : Vals64)
	{
		TArray<uint8> Buffer;
		FProtoWriter W(Buffer);
		W.WriteZigZag64(V);
		FProtoReader R(Buffer);
		int64 Out = 0;
		REQUIRE(R.ReadZigZag64(Out));
		CHECK(Out == V);
	}
}

TEST_CASE("ProtoCore::Primitives::FixedLittleEndian", "[ProtoCore][WireCompat][MustPass]")
{
	// Fixed32 must be little-endian on the wire regardless of host endianness.
	TArray<uint8> Buffer;
	FProtoWriter W(Buffer);
	W.WriteFixed32(0x01020304u);
	REQUIRE(Buffer.Num() == 4);
	CHECK(Buffer[0] == 0x04);
	CHECK(Buffer[1] == 0x03);
	CHECK(Buffer[2] == 0x02);
	CHECK(Buffer[3] == 0x01);

	FProtoReader R(Buffer);
	uint32 Out = 0;
	REQUIRE(R.ReadFixed32(Out));
	CHECK(Out == 0x01020304u);
}

TEST_CASE("ProtoCore::Reader::SkipUnknownField", "[ProtoCore][WireCompat][MustPass]")
{
	// Start from the canonical Timestamp golden (seconds=12345, nanos=678),
	// append an unknown length-delimited field #5, then parse with the mirror:
	// the unknown field must be skipped cleanly and known fields preserved.
	// protoc --encode=google.protobuf.Timestamp ("seconds: 12345  nanos: 678")
	static const uint8 Golden[] = {
		0x08, 0xb9, 0x60,       // seconds = 12345
		0x10, 0xa6, 0x05,       // nanos = 678
	};

	TArray<uint8> Bytes = AsArray(Golden);
	{
		FProtoWriter W(Bytes);
		W.WriteStringField(5, TEXT("junk")); // unknown field
	}

	FTestTimestamp Ue;
	REQUIRE(Ue.ParseFromArray(Bytes));
	CHECK(Ue.Seconds == 12345);
	CHECK(Ue.Nanos == 678);
}
