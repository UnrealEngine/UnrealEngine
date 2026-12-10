// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Hash/Blake3.h"

namespace ASDTool
{

//--------------------------------------------------------------------------------------------------
// Blake3 field helpers shared by identity hashes (DDC cache keys, compile inputs).
//
// Every variable-length field is length-prefixed so "AB"+"C" cannot collide with "A"+"BC".
//--------------------------------------------------------------------------------------------------

/** Mix a uint64 byte length followed by the bytes. */
inline void UpdateLenBytes(FBlake3& Hasher, const void* Data, int64 Size)
{
	const uint64 Len = static_cast<uint64>(Size);
	Hasher.Update(&Len, sizeof(Len));
	if (Size > 0)
	{
		Hasher.Update(Data, Size);
	}
}

/** Mix the raw bytes of a fixed-size value. Callers must ensure T has no uninitialized padding. */
template<typename T>
inline void UpdatePOD(FBlake3& Hasher, const T& Value)
{
	Hasher.Update(&Value, sizeof(T));
}

/** Mix a string as length-prefixed UTF-8. */
inline void UpdateLenString(FBlake3& Hasher, const FString& Value)
{
	const auto Utf8 = StringCast<UTF8CHAR>(*Value);
	UpdateLenBytes(Hasher, Utf8.Get(), Utf8.Length());
}

} // namespace ASDTool
