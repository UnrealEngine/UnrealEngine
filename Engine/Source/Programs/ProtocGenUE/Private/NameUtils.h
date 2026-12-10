// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Pure-string naming helpers implementing the FROZEN naming rules:
//   package demo.v1            -> namespace demo::v1
//   message Foo                -> struct FFoo
//   nested message Outer.Inner -> struct FOuter_Inner (same namespace, mangled prefix)
//   enum Bar                   -> enum class EBar : int32 (proto3 open enum)
//   SCREAMING_SNAKE value      -> UpperCamel value (COLOR_UNSPECIFIED -> ColorUnspecified)
//   field snake_case           -> UpperCamel member + FieldNumber_<UpperCamel>
//
// These operate purely on std::string so they can be unit-reasoned without the descriptor
// objects, but the higher-level functions take protobuf descriptors.

#pragma once

#include "ProtobufIncludes.h"
#include <string>
#include <string_view>

namespace ProtocGenUE
{
	// snake_case / lowerCamel / arbitrary identifier -> UpperCamelCase.
	// "a_int32" -> "AInt32", "id" -> "Id", "p_map" -> "PMap".
	std::string ToUpperCamel(std::string_view Identifier);

	// SCREAMING_SNAKE_CASE -> UpperCamelCase. "COLOR_UNSPECIFIED" -> "ColorUnspecified".
	std::string ScreamingSnakeToUpperCamel(std::string_view Identifier);

	// package "demo.v1" -> "demo::v1". Empty package -> empty string (global namespace).
	std::string PackageToNamespace(std::string_view Package);

	// C++ struct name for a message, including nested-type mangling but WITHOUT namespace.
	// Outer       -> "FOuter"
	// Outer.Inner -> "FOuter_Inner"
	std::string MessageStructName(const google::protobuf::Descriptor* Message);

	// C++ enum name for an enum, including nested-type mangling but WITHOUT namespace.
	// Color                 -> "EColor"
	// message Foo { enum Bar } -> "EFoo_Bar"
	std::string EnumName(const google::protobuf::EnumDescriptor* Enum);

	// Globally-qualified C++ type name (::namespace::Name) for a message, e.g. "::demo::v1::FInner".
	// The leading '::' keeps a reference to package a.b from resolving to <current ns>::a::b.
	// A message in the empty package is just "FInner".
	std::string QualifiedMessageName(const google::protobuf::Descriptor* Message);

	// Globally-qualified C++ enum name, e.g. "::demo::v1::EColor".
	std::string QualifiedEnumName(const google::protobuf::EnumDescriptor* Enum);

	// gRPC service stub class name, WITHOUT namespace. Greeter -> "FGreeterStub".
	std::string ServiceStubName(const google::protobuf::ServiceDescriptor* Service);

	// gRPC ServiceName constexpr value, dot-joined using RAW proto names:
	// "<file package>.<RAW service name>", e.g. "demo.v1.Greeter".
	std::string GrpcServiceName(const google::protobuf::ServiceDescriptor* Service);

	// gRPC method :path using RAW proto names:
	// "/<package>.<RAW service>/<RAW method>", e.g. "/demo.v1.Greeter/Ping".
	std::string GrpcMethodPath(const google::protobuf::MethodDescriptor* Method);

	// C++ type name for an RPC request/response message: unqualified when the
	// message's namespace == NamespaceContext, else globally qualified ("::a::b::FMsg").
	std::string MessageTypeInNamespace(const google::protobuf::Descriptor* Message,
		const std::string& NamespaceContext);

	// Member field name (UpperCamel) for a field. "a_int32" -> "AInt32".
	std::string FieldMemberName(const google::protobuf::FieldDescriptor* Field);

	// constexpr field-number constant name. "a_int32" -> "FieldNumber_AInt32".
	std::string FieldNumberConstName(const google::protobuf::FieldDescriptor* Field);

	// Enum value member name (UpperCamel) for an enum value.
	std::string EnumValueName(const google::protobuf::EnumValueDescriptor* Value);

	// Output filename (relative, forward slashes) for a proto file with the given suffix.
	// "foo/bar.proto" + ".pb.h" -> "foo/bar.pb.h".
	std::string OutputFileName(const google::protobuf::FileDescriptor* File, const char* Suffix);

	// Include path string (relative, forward slashes) for the generated header of a file.
	// "foo/bar.proto" -> "foo/bar.pb.h".
	std::string HeaderIncludePath(const google::protobuf::FileDescriptor* File);

	// Include-guard / uppercase token derived from a file path (unused by #pragma once builds
	// but handy for diagnostics).
	std::string SanitizeForToken(const std::string& In);
}
