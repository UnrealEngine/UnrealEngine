// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcError.h"

// Standard gRPC / HTTP/2 header name constants, request-header construction, trailer parsing, and the
// 'grpc-message' percent-encoding used to escape non-ASCII / control bytes on the wire.
namespace UE::Grpc
{
	struct FGrpcCallOptions;
	struct FGrpcMetadata;

	// HTTP/2 pseudo-headers and gRPC well-known header names.
	GRPCCORE_API extern const TCHAR* const Header_Path;          // ":path"
	GRPCCORE_API extern const TCHAR* const Header_Method;        // ":method"
	GRPCCORE_API extern const TCHAR* const Header_Scheme;        // ":scheme"
	GRPCCORE_API extern const TCHAR* const Header_Authority;     // ":authority"
	GRPCCORE_API extern const TCHAR* const Header_ContentType;   // "content-type"
	GRPCCORE_API extern const TCHAR* const Header_TE;            // "te"
	GRPCCORE_API extern const TCHAR* const Header_Authorization; // "authorization"
	GRPCCORE_API extern const TCHAR* const Header_GrpcTimeout;   // "grpc-timeout"
	GRPCCORE_API extern const TCHAR* const Header_GrpcStatus;    // "grpc-status"
	GRPCCORE_API extern const TCHAR* const Header_GrpcMessage;   // "grpc-message"
	GRPCCORE_API extern const TCHAR* const ContentType_Grpc;     // "application/grpc"

	// Builds the standard gRPC request headers into OutHeaders: content-type, te=trailers, and (from
	// Options) authorization Bearer token, grpc-timeout, and any custom metadata. Pseudo-headers
	// (:method/:scheme/:authority/:path) are the transport's responsibility (it knows them from
	// StartStream args) and are NOT added here. Custom metadata keys the stack owns are dropped with one Warning
	// per call: pseudo-headers (':' prefix), content-type, te, grpc-timeout, grpc-status, grpc-message,
	// grpc-encoding, grpc-accept-encoding, and authorization when Options.AuthToken is set.
	GRPCCORE_API void BuildRequestHeaders(const FString& Authority, const FString& Path, const FGrpcCallOptions& Options, FGrpcMetadata& OutHeaders);

	// Maps response trailers to an FGrpcError. A missing 'grpc-status' yields Unknown; an unparseable
	// value yields Unknown; the 'grpc-message' trailer is percent-decoded into Message.
	GRPCCORE_API FGrpcError ParseTrailers(const FGrpcMetadata& Trailers);

	// Percent-encodes a 'grpc-message' value per the gRPC spec: bytes outside 0x20..0x7E (and '%'
	// itself) become %XX (upper-case hex), operating on the UTF-8 encoding of the string.
	GRPCCORE_API FString PercentEncodeGrpcMessage(const FString& In);

	// Inverse of PercentEncodeGrpcMessage. Invalid escapes are passed through literally.
	GRPCCORE_API FString PercentDecodeGrpcMessage(const FString& In);
}
