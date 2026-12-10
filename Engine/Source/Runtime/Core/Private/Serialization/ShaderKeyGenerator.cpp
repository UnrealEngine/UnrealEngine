// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/ShaderKeyGenerator.h"

#include "Hash/Blake3.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "Hash/ShaderHash.h"
#include "String/BytesToHex.h"

void FShaderKeyGenerator::Append(const FBlake3Hash& Value)
{
	switch (OutputType)
	{
	case EOutputType::Text:
		// Lowercase hex, byte-identical to WriteToString<>(Value) previously used.
		*ResultString << Value;
		return;
	case EOutputType::Binary:
		ResultFunc(&Value, sizeof(Value));
		return;
	default:
		checkNoEntry();
	}
}

void FShaderKeyGenerator::Append(const FGuid& Value)
{
	switch (OutputType)
	{
	case EOutputType::Text:
		Value.AppendString(*ResultString, EGuidFormats::Digits);
		return;
	case EOutputType::Binary:
		ResultFunc(&Value, sizeof(Value));
		return;
	default:
		checkNoEntry();
	}
}

void FShaderKeyGenerator::Append(const FSHAHash& Value)
{
	switch (OutputType)
	{
	case EOutputType::Text:
		// Uppercase hex, byte-identical to FSHAHash::AppendString previously used.
		UE::String::BytesToHex(Value.Hash, *ResultString);
		return;
	case EOutputType::Binary:
		ResultFunc(&Value.Hash, sizeof(Value.Hash));
		return;
	default:
		checkNoEntry();
	}
}

void FShaderKeyGenerator::Append(const FShaderHash& Value)
{
	switch (OutputType)
	{
	case EOutputType::Text:
	{
		// Uppercase hex of the canonical byte array, byte-identical to FXxHash64::AppendString.
		uint8 Bytes[sizeof(uint64)];
		Value.ToByteArray(Bytes);
		UE::String::BytesToHex(MakeArrayView(Bytes), *ResultString);
		return;
	}
	case EOutputType::Binary:
		ResultFunc(&Value.Hash, sizeof(Value.Hash));
		return;
	default:
		checkNoEntry();
	}
}
