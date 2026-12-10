// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ProtobufIncludes.h"
#include "NameUtils.h"

#include <string>
#include <vector>

namespace ProtocGenUE
{
	// Lightweight indentation-aware string builder used by the header/source emitters.
	class FCodeWriter
	{
	public:
		void Indent()   { ++IndentLevel; }
		void Outdent()  { if (IndentLevel > 0) { --IndentLevel; } }

		// Emit a line at the current indent level (no trailing whitespace added beyond '\n').
		void Line(const std::string& Text)
		{
			if (!Text.empty())
			{
				for (int32 i = 0; i < IndentLevel; ++i) { Buffer += "    "; }
				Buffer += Text;
			}
			Buffer += "\n";
		}

		void Blank() { Buffer += "\n"; }

		// Emit raw text with no indentation handling (used for multi-line literals).
		void Raw(const std::string& Text) { Buffer += Text; }

		const std::string& Str() const { return Buffer; }

	private:
		std::string Buffer;
		int32 IndentLevel = 0;
	};

	// ---- Shared field-classification helpers (defined in UeCodeGenerator.cpp) ----

	// The UE member declaration type for a field, e.g. "int32", "FString", "TArray<int32>",
	// "TOptional<int32>", "TProtoMessageBox<FInner>", "TMap<int32, FString>". String-keyed maps use
	// case-sensitive key functions: "TMap<FString, int32, FDefaultSetAllocator, TProtoStringMapKeyFuncs<int32>>".
	std::string FieldMemberType(const google::protobuf::FieldDescriptor* Field);

	// The default initializer suffix for a member declaration, e.g. " = 0", " = false",
	// " = EColor::ColorUnspecified", or "" (for FString/TArray/TOptional/TMap/TVariant).
	std::string FieldDefaultInit(const google::protobuf::FieldDescriptor* Field);

	// EProtoWireType enumerator name for a field's wire type, e.g. "Varint", "Fixed32",
	// "Fixed64", "LengthDelimited".
	std::string WireTypeEnumerator(const google::protobuf::FieldDescriptor* Field);

	// True if the singular scalar/enum field is packable when repeated (numeric/bool/enum).
	bool IsScalarPackable(const google::protobuf::FieldDescriptor* Field);

	// The C++ scalar element type for a singular (or repeated-element) scalar/enum/string field.
	std::string ScalarElementType(const google::protobuf::FieldDescriptor* Field);

	// The member/element type for a MAP value field. Message-typed values are heap-indirected via
	// TProtoMessageBox<FMsg> (so recursive/self-referential map values like map<string, Schema> in
	// Schema do not require a complete type at the TMap member declaration). Scalar/enum/string/bytes
	// values are returned unchanged. ValueField is the synthetic map-entry's map_value() field.
	std::string MapValueMemberType(const google::protobuf::FieldDescriptor* ValueField);

	// The element type for a REPEATED field. Message-typed elements are heap-indirected via
	// TProtoMessageBox<FMsg> (uniform, recursion-proof); scalar/enum/string/bytes elements unchanged.
	std::string RepeatedElemMemberType(const google::protobuf::FieldDescriptor* Field);

	// True if a oneof member is a message alternative that must be heap-indirected via TProtoMessageBox
	// because its message type is (directly or through other oneof message alternatives) the message
	// that contains the oneof, e.g. message Tree { oneof node { Tree child = 1; int32 leaf = 2; } }.
	// A TVariant stores its alternatives inline, so such a cycle could not compile unboxed.
	bool IsOneofAlternativeBoxed(const google::protobuf::FieldDescriptor* Field);

	// The TVariant alternative type for a oneof member: TProtoMessageBox<FMsg> for a boxed recursive
	// message alternative (see IsOneofAlternativeBoxed), otherwise ScalarElementType(Field).
	std::string OneofAlternativeType(const google::protobuf::FieldDescriptor* Field);

	// True if a map-value / repeated element of this field's type is heap-indirected via
	// TProtoMessageBox (i.e. it is a message-typed value). Used by the source emitters to decide
	// whether to wrap/unwrap the box.
	bool IsBoxedMessageType(const google::protobuf::FieldDescriptor* Field);

	// The protoc-gen-ue CodeGenerator implementation. One .pb.h + one .pb.cc per .proto file.
	class FUeCodeGenerator : public google::protobuf::compiler::CodeGenerator
	{
	public:
		bool Generate(
			const google::protobuf::FileDescriptor* File,
			const std::string& Parameter,
			google::protobuf::compiler::GeneratorContext* Context,
			std::string* Error) const override;

		uint64_t GetSupportedFeatures() const override
		{
			return FEATURE_PROTO3_OPTIONAL;
		}
	};

	// Header / source emitters (HeaderGenerator.cpp, SourceGenerator.cpp).
	void GenerateHeader(const google::protobuf::FileDescriptor* File, FCodeWriter& Out);
	void GenerateSource(const google::protobuf::FileDescriptor* File, FCodeWriter& Out);

	// gRPC service-stub emitters (GrpcStubGenerator.cpp). Emitted only in "grpc" mode;
	// Generate always writes both .grpc.pb.h and .grpc.pb.cc, even for files with no services.
	void GenerateGrpcHeader(const google::protobuf::FileDescriptor* File, FCodeWriter& Out);
	void GenerateGrpcSource(const google::protobuf::FileDescriptor* File, FCodeWriter& Out);
}
