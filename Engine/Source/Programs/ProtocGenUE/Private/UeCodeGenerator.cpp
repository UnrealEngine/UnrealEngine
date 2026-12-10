// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UeCodeGenerator.h"

#include <cstring>
#include <memory>
#include <set>

namespace ProtocGenUE
{
	using google::protobuf::FieldDescriptor;
	using google::protobuf::Descriptor;
	using google::protobuf::FileDescriptor;

	bool IsScalarPackable(const FieldDescriptor* Field)
	{
		switch (Field->cpp_type())
		{
		case FieldDescriptor::CPPTYPE_INT32:
		case FieldDescriptor::CPPTYPE_INT64:
		case FieldDescriptor::CPPTYPE_UINT32:
		case FieldDescriptor::CPPTYPE_UINT64:
		case FieldDescriptor::CPPTYPE_DOUBLE:
		case FieldDescriptor::CPPTYPE_FLOAT:
		case FieldDescriptor::CPPTYPE_BOOL:
		case FieldDescriptor::CPPTYPE_ENUM:
			return true;
		default:
			return false; // string, bytes, message are never packed
		}
	}

	std::string ScalarElementType(const FieldDescriptor* Field)
	{
		switch (Field->type())
		{
		case FieldDescriptor::TYPE_DOUBLE:   return "double";
		case FieldDescriptor::TYPE_FLOAT:    return "float";
		case FieldDescriptor::TYPE_INT64:    return "int64";
		case FieldDescriptor::TYPE_SINT64:   return "int64";
		case FieldDescriptor::TYPE_SFIXED64: return "int64";
		case FieldDescriptor::TYPE_UINT64:   return "uint64";
		case FieldDescriptor::TYPE_FIXED64:  return "uint64";
		case FieldDescriptor::TYPE_INT32:    return "int32";
		case FieldDescriptor::TYPE_SINT32:   return "int32";
		case FieldDescriptor::TYPE_SFIXED32: return "int32";
		case FieldDescriptor::TYPE_UINT32:   return "uint32";
		case FieldDescriptor::TYPE_FIXED32:  return "uint32";
		case FieldDescriptor::TYPE_BOOL:     return "bool";
		case FieldDescriptor::TYPE_STRING:   return "FString";
		case FieldDescriptor::TYPE_BYTES:    return "TArray<uint8>";
		case FieldDescriptor::TYPE_ENUM:     return QualifiedEnumName(Field->enum_type());
		case FieldDescriptor::TYPE_MESSAGE:
		case FieldDescriptor::TYPE_GROUP:    return QualifiedMessageName(Field->message_type());
		default:                             return "int32";
		}
	}

	std::string WireTypeEnumerator(const FieldDescriptor* Field)
	{
		switch (Field->type())
		{
		case FieldDescriptor::TYPE_DOUBLE:
		case FieldDescriptor::TYPE_FIXED64:
		case FieldDescriptor::TYPE_SFIXED64:
			return "Fixed64";
		case FieldDescriptor::TYPE_FLOAT:
		case FieldDescriptor::TYPE_FIXED32:
		case FieldDescriptor::TYPE_SFIXED32:
			return "Fixed32";
		case FieldDescriptor::TYPE_STRING:
		case FieldDescriptor::TYPE_BYTES:
		case FieldDescriptor::TYPE_MESSAGE:
		case FieldDescriptor::TYPE_GROUP:
			return "LengthDelimited";
		default:
			return "Varint"; // int*/uint*/sint*/bool/enum
		}
	}

	bool IsBoxedMessageType(const FieldDescriptor* Field)
	{
		return Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE;
	}

	namespace
	{
		// True if Target is reachable from From by following oneof message alternatives (From == Target counts).
		bool ReachesThroughOneofs(const Descriptor* From, const Descriptor* Target, std::set<const Descriptor*>& Visited)
		{
			if (From == Target)
			{
				return true;
			}
			if (!Visited.insert(From).second)
			{
				return false;
			}
			for (int o = 0; o < From->real_oneof_decl_count(); ++o)
			{
				const google::protobuf::OneofDescriptor* Oneof = From->real_oneof_decl(o);
				for (int f = 0; f < Oneof->field_count(); ++f)
				{
					const FieldDescriptor* Alt = Oneof->field(f);
					if (Alt->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE
						&& ReachesThroughOneofs(Alt->message_type(), Target, Visited))
					{
						return true;
					}
				}
			}
			return false;
		}
	}

	bool IsOneofAlternativeBoxed(const FieldDescriptor* Field)
	{
		if (Field->real_containing_oneof() == nullptr || Field->cpp_type() != FieldDescriptor::CPPTYPE_MESSAGE)
		{
			return false;
		}
		std::set<const Descriptor*> Visited;
		return ReachesThroughOneofs(Field->message_type(), Field->containing_type(), Visited);
	}

	std::string OneofAlternativeType(const FieldDescriptor* Field)
	{
		if (IsOneofAlternativeBoxed(Field))
		{
			return "TProtoMessageBox<" + ScalarElementType(Field) + ">";
		}
		return ScalarElementType(Field);
	}

	std::string MapValueMemberType(const FieldDescriptor* ValueField)
	{
		// Message-typed map values are heap-indirected so recursive/self-referential value types
		// (e.g. map<string, Schema> inside Schema) compile with only a forward declaration. The
		// TMap stores TPair<Key, TProtoMessageBox<FMsg>> inline; the box is a TUniquePtr wrapper,
		// complete & POD-trait-safe without the value type being complete.
		if (ValueField->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
		{
			return "TProtoMessageBox<" + ScalarElementType(ValueField) + ">";
		}
		return ScalarElementType(ValueField);
	}

	std::string RepeatedElemMemberType(const FieldDescriptor* Field)
	{
		// Box ALL repeated message elements (uniform with map values / singular fields and
		// recursion-proof). Scalar/enum/string/bytes repeated elements stay raw.
		if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
		{
			return "TProtoMessageBox<" + ScalarElementType(Field) + ">";
		}
		return ScalarElementType(Field);
	}

	std::string FieldMemberType(const FieldDescriptor* Field)
	{
		if (Field->is_map())
		{
			const FieldDescriptor* Key = Field->message_type()->map_key();
			const FieldDescriptor* Value = Field->message_type()->map_value();
			const std::string ValueType = MapValueMemberType(Value);
			if (Key->type() == FieldDescriptor::TYPE_STRING)
			{
				// Protobuf map keys are byte strings: compare and hash them case-sensitively
				// (TMap<FString, V>'s default key functions ignore case).
				return "TMap<FString, " + ValueType + ", FDefaultSetAllocator, TProtoStringMapKeyFuncs<" + ValueType + ">>";
			}
			return "TMap<" + ScalarElementType(Key) + ", " + ValueType + ">";
		}

		if (Field->is_repeated())
		{
			return "TArray<" + RepeatedElemMemberType(Field) + ">";
		}

		// Singular message -> always presence. Use TProtoMessageBox (heap-backed) rather than TOptional so
		// RECURSIVE/self-referential messages (e.g. Schema { optional Schema items; }) and forward-declared
		// imported message types work. Same IsSet()/GetValue()/operator= surface as TOptional.
		if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
		{
			return "TProtoMessageBox<" + ScalarElementType(Field) + ">";
		}

		// Oneof members are stored in the TVariant, not as standalone members.
		// (HeaderGenerator handles oneof grouping; this path is for non-oneof singular fields.)

		// proto3 explicit optional scalar -> TOptional<T>.
		if (Field->has_presence() && Field->real_containing_oneof() == nullptr)
		{
			return "TOptional<" + ScalarElementType(Field) + ">";
		}

		// Implicit-presence scalar/enum/string/bytes.
		return ScalarElementType(Field);
	}

	std::string FieldDefaultInit(const FieldDescriptor* Field)
	{
		// Containers and optionals are default-constructed empty.
		if (Field->is_repeated() || Field->is_map())
		{
			return "";
		}
		if (Field->cpp_type() == FieldDescriptor::CPPTYPE_MESSAGE)
		{
			return ""; // TProtoMessageBox<>
		}
		if (Field->has_presence() && Field->real_containing_oneof() == nullptr)
		{
			return ""; // TOptional<scalar>
		}

		switch (Field->cpp_type())
		{
		case FieldDescriptor::CPPTYPE_INT32:
		case FieldDescriptor::CPPTYPE_INT64:
		case FieldDescriptor::CPPTYPE_UINT32:
		case FieldDescriptor::CPPTYPE_UINT64:
			return " = 0";
		case FieldDescriptor::CPPTYPE_FLOAT:
			return " = 0.f";
		case FieldDescriptor::CPPTYPE_DOUBLE:
			return " = 0.0";
		case FieldDescriptor::CPPTYPE_BOOL:
			return " = false";
		case FieldDescriptor::CPPTYPE_ENUM:
		{
			// Default = enum value 0 (proto3 requires a 0 value), mapped UpperCamel.
			const google::protobuf::EnumDescriptor* Enum = Field->enum_type();
			const google::protobuf::EnumValueDescriptor* Zero = Enum->FindValueByNumber(0);
			const std::string ValueName = Zero ? EnumValueName(Zero) : EnumValueName(Enum->value(0));
			return " = " + QualifiedEnumName(Enum) + "::" + ValueName;
		}
		case FieldDescriptor::CPPTYPE_STRING:
			return ""; // FString / TArray<uint8> default-empty
		default:
			return "";
		}
	}

	namespace
	{
		// No UE-native code is generated for the google/protobuf well-known types (WKT), so a field or RPC
		// that uses one would reference an undeclared type and a header that does not exist.
		bool IsWellKnownTypeFile(const FileDescriptor* TypeFile)
		{
			return std::string(TypeFile->name()).rfind("google/protobuf/", 0) == 0;
		}

		// If Field's message or enum type is a well-known type, populate *Error and return false.
		// ElementName names the proto element that uses the type (message.field).
		bool CheckFieldTypeNotWellKnown(const FileDescriptor* File, const FieldDescriptor* Field,
			const std::string& ElementName, std::string* Error)
		{
			const FileDescriptor* TypeFile = nullptr;
			std::string TypeName;
			if (Field->message_type() != nullptr)
			{
				TypeFile = Field->message_type()->file();
				TypeName = std::string(Field->message_type()->full_name());
			}
			else if (Field->enum_type() != nullptr)
			{
				TypeFile = Field->enum_type()->file();
				TypeName = std::string(Field->enum_type()->full_name());
			}
			if (TypeFile != nullptr && IsWellKnownTypeFile(TypeFile))
			{
				*Error = "protoc-gen-ue: well-known types are not supported. File: " + std::string(File->name())
					+ ", field: " + ElementName + ", type: " + TypeName + " (" + std::string(TypeFile->name()) + ")";
				return false;
			}
			return true;
		}

		// Validate that a file uses only supported features; on failure populate *Error.
		// Messages and services are independent outputs: message mode emits the message types and
		// simply IGNORES any services (the message generator only walks message_type_*), while grpc
		// mode emits the service stubs. UBT runs BOTH passes on a service-bearing proto in a GrpcCore
		// module, so message mode must NOT error on services - it just doesn't emit stubs. (A module
		// that wants stubs depends on GrpcCore, which is what makes UBT run the grpc pass.)
		//
		// Only proto3 is supported (proto2 / editions semantics such as required fields, defaults and
		// closed enums are not generated). Fields of a well-known type are rejected in both modes;
		// RPCs that use a well-known type are rejected in grpc mode only, since message mode ignores
		// services. A merely imported but unused WKT file (e.g. a dead any.proto import) is allowed.
		bool ValidateFile(const FileDescriptor* File, bool bIsProto3, bool bGrpcMode, std::string* Error)
		{
			if (!bIsProto3)
			{
				*Error = "protoc-gen-ue: only proto3 files are supported (use syntax = \"proto3\";). File: " + std::string(File->name());
				return false;
			}

			if (bGrpcMode)
			{
				for (int s = 0; s < File->service_count(); ++s)
				{
					const google::protobuf::ServiceDescriptor* Service = File->service(s);
					for (int m = 0; m < Service->method_count(); ++m)
					{
						const google::protobuf::MethodDescriptor* Method = Service->method(m);
						for (const Descriptor* Type : { Method->input_type(), Method->output_type() })
						{
							if (IsWellKnownTypeFile(Type->file()))
							{
								*Error = "protoc-gen-ue: well-known types are not supported. File: " + std::string(File->name())
									+ ", rpc: " + std::string(Service->full_name()) + "." + std::string(Method->name())
									+ ", type: " + std::string(Type->full_name()) + " (" + std::string(Type->file()->name()) + ")";
								return false;
							}
						}
					}
				}
			}

			if (File->extension_count() > 0)
			{
				*Error = "protoc-gen-ue (Phase 1): top-level extensions are not supported. File: " + std::string(File->name());
				return false;
			}

			// Recursively check messages for groups / extensions.
			std::vector<const Descriptor*> Stack;
			for (int i = 0; i < File->message_type_count(); ++i) { Stack.push_back(File->message_type(i)); }
			while (!Stack.empty())
			{
				const Descriptor* Msg = Stack.back();
				Stack.pop_back();
				if (Msg->extension_count() > 0)
				{
					*Error = "protoc-gen-ue (Phase 1): message extensions are not supported. Message: " + std::string(Msg->full_name());
					return false;
				}
				for (int i = 0; i < Msg->field_count(); ++i)
				{
					const FieldDescriptor* Field = Msg->field(i);
					if (Field->type() == FieldDescriptor::TYPE_GROUP)
					{
						*Error = "protoc-gen-ue (Phase 1): group fields are not supported. Field: " + std::string(Field->full_name());
						return false;
					}
					// Covers singular, repeated and oneof members; for a map check the value type (the
					// synthetic map-entry message itself lives in this file).
					const FieldDescriptor* TypedField = Field->is_map() ? Field->message_type()->map_value() : Field;
					if (!CheckFieldTypeNotWellKnown(File, TypedField, std::string(Field->full_name()), Error))
					{
						return false;
					}
				}

				// A oneof becomes TVariant<FEmptyVariantState, T1, T2, ...> where Ti is the
				// member's C++ type. If two members map to the SAME C++ type the variant has
				// duplicate alternatives, which is ill-formed (Get<T>()/Set<T>() ambiguous).
				// real_oneof_decl_* excludes the synthetic oneofs proto3 'optional' creates.
				for (int i = 0; i < Msg->real_oneof_decl_count(); ++i)
				{
					const google::protobuf::OneofDescriptor* Oneof = Msg->real_oneof_decl(i);
					std::vector<std::string> SeenTypes;
					for (int f = 0; f < Oneof->field_count(); ++f)
					{
						std::string ElemType = OneofAlternativeType(Oneof->field(f));
						for (const std::string& Prev : SeenTypes)
						{
							if (Prev == ElemType)
							{
								*Error = "protoc-gen-ue (Phase 1): oneof '" + std::string(Oneof->name())
									+ "' in message " + std::string(Msg->full_name())
									+ " has multiple members of the same generated type (" + ElemType
									+ "), which would produce an ill-formed TVariant. Give them distinct types or split the oneof.";
								return false;
							}
						}
						SeenTypes.push_back(ElemType);
					}
				}
				for (int i = 0; i < Msg->nested_type_count(); ++i)
				{
					// Skip synthetic map-entry messages (they are handled inline as TMap).
					if (!Msg->nested_type(i)->options().map_entry())
					{
						Stack.push_back(Msg->nested_type(i));
					}
				}
			}
			return true;
		}

		void WriteStreamString(google::protobuf::compiler::GeneratorContext* Context,
			const std::string& FileName, const std::string& Content)
		{
			std::unique_ptr<google::protobuf::io::ZeroCopyOutputStream> Stream(Context->Open(FileName));
			void* Data = nullptr;
			int Size = 0;
			size_t Written = 0;
			const size_t Total = Content.size();
			while (Written < Total && Stream->Next(&Data, &Size))
			{
				const size_t Chunk = static_cast<size_t>(Size) < (Total - Written)
					? static_cast<size_t>(Size) : (Total - Written);
				std::memcpy(Data, Content.data() + Written, Chunk);
				Written += Chunk;
				if (static_cast<size_t>(Size) > Chunk)
				{
					Stream->BackUp(static_cast<int>(static_cast<size_t>(Size) - Chunk));
				}
			}
		}
	}

	namespace
	{
		// The plugin parameter is a comma-separated list of tokens (protoc convention).
		// gRPC stub mode is selected when one of those tokens is exactly "grpc".
		bool ParameterHasGrpc(const std::string& Parameter)
		{
			size_t Start = 0;
			while (Start <= Parameter.size())
			{
				size_t Comma = Parameter.find(',', Start);
				const size_t End = (Comma == std::string::npos) ? Parameter.size() : Comma;
				if (Parameter.compare(Start, End - Start, "grpc") == 0)
				{
					return true;
				}
				if (Comma == std::string::npos) { break; }
				Start = Comma + 1;
			}
			return false;
		}
	}

	bool FUeCodeGenerator::Generate(
		const FileDescriptor* File,
		const std::string& Parameter,
		google::protobuf::compiler::GeneratorContext* Context,
		std::string* Error) const
	{
		const bool bGrpcMode = ParameterHasGrpc(Parameter);

		const bool bIsProto3 = GetEdition(*File) == google::protobuf::EDITION_PROTO3;
		if (!ValidateFile(File, bIsProto3, bGrpcMode, Error))
		{
			return false;
		}

		if (bGrpcMode)
		{
			// gRPC stub mode: emit ONLY the service stubs (message types are owned by the separate
			// UECpp message-mode invocation). ALWAYS emit both .grpc.pb.h and .grpc.pb.cc - even for a
			// file with no services, in which case they are empty apart from includes - because UBT
			// tracks both as produced outputs and compiles the .cc (matching stock grpc_cpp_plugin).
			// This also tolerates UBT's "service" substring heuristic false-positiving on a comment.

			{
				FCodeWriter HeaderOut;
				GenerateGrpcHeader(File, HeaderOut);
				WriteStreamString(Context, OutputFileName(File, ".grpc.pb.h"), HeaderOut.Str());
			}
			{
				FCodeWriter SourceOut;
				GenerateGrpcSource(File, SourceOut);
				WriteStreamString(Context, OutputFileName(File, ".grpc.pb.cc"), SourceOut.Str());
			}
			return true;
		}

		{
			FCodeWriter HeaderOut;
			GenerateHeader(File, HeaderOut);
			WriteStreamString(Context, OutputFileName(File, ".pb.h"), HeaderOut.Str());
		}
		{
			FCodeWriter SourceOut;
			GenerateSource(File, SourceOut);
			WriteStreamString(Context, OutputFileName(File, ".pb.cc"), SourceOut.Str());
		}
		return true;
	}
}
