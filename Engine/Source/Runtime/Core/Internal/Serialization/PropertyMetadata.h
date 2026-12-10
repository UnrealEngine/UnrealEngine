// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FArchive;

#if WITH_EDITOR
// RAII helper for writing Property Metadata
struct FPropertyMetadataWriter
{
	CORE_API FPropertyMetadataWriter(const ANSICHAR* InMessage, FArchive& InAr);
	CORE_API ~FPropertyMetadataWriter();

	const ANSICHAR* Message;
	FArchive& Ar;
	bool bWritingMetadata = false;

	static const ANSICHAR* PropertyBeginPrefix;
	static const ANSICHAR* PropertyEndPrefix;
	static const ANSICHAR* PropertySuffix;
};

// For simple properties
#define SERIALIZE_PROPERTY(InAr, InVar) \
	{FPropertyMetadataWriter ANONYMOUS_VARIABLE(MetadataWriter_)(#InVar, InAr); InAr << InVar; }

// For blocks of serialization under a named scope:
#define SERIALIZE_PROPERTY_SCOPE(InAr, InName) \
	FPropertyMetadataWriter ANONYMOUS_VARIABLE(MetadataWriter_)(InName, InAr);

// For serializing an expression/call under a named scope:
#define SERIALIZE_PROPERTY_BLOCK(InAr, InName, ...) \
	{ FPropertyMetadataWriter ANONYMOUS_VARIABLE(MetadataWriter_)(InName, InAr); __VA_ARGS__; }

#else

#define SERIALIZE_PROPERTY(InAr, InVar) InAr << InVar
#define SERIALIZE_PROPERTY_SCOPE(InAr, InName)
#define SERIALIZE_PROPERTY_BLOCK(InAr, InName, ...) { __VA_ARGS__; }

#endif

namespace FPropertyMetadata
{
	CORE_API bool ShouldWriteMetadata(FArchive& Ar);
}
