// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// Shared JSON helpers for the ASD side files (published manifest, installed-PSDB sidecar). Private
// to the module: the on-disk shapes differ, but both need the same hash and decimal-string
// encodings, so the encoding rules live in one place.

namespace ASDCore
{

using FASDJsonWriter = TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>;
using FASDJsonWriterFactory = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>;

inline void WriteHashField(const TSharedRef<FASDJsonWriter>& Writer, const TCHAR* FieldName, const FIoHash& Hash)
{
	Writer->WriteValue(FieldName, LexToString(Hash));
}

/** Missing or malformed hash fields decay to FIoHash::Zero rather than failing the parse. A zero
 *  hash compares unequal to every real hash, so a file that omits one simply forces a download
 *  instead of breaking the client. */
inline FIoHash ReadHashField(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName)
{
	FString HashString;
	if (!Object->TryGetStringField(FieldName, HashString))
	{
		return FIoHash::Zero;
	}

	FIoHash Hash;
	if (!TryLexFromString(Hash, FStringView(HashString)))
	{
		return FIoHash::Zero;
	}

	return Hash;
}

/** uint64 fields are stored as strings because they exceed JSON number precision. */
inline bool ReadDecimalStringField(const TSharedPtr<FJsonObject>& Object, const TCHAR* FieldName, uint64& OutValue)
{
	FString ValueString;
	if (!Object->TryGetStringField(FieldName, ValueString))
	{
		return false;
	}

	return LexTryParseString(OutValue, *ValueString);
}

inline bool SaveJsonToFile(const FString& FilePath, const FString& Json, FString& OutError)
{
	if (!FFileHelper::SaveStringToFile(Json, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Could not write '%s'"), *FilePath);
		return false;
	}

	return true;
}

} // namespace ASDCore
