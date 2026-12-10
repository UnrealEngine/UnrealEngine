// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/OutputDevice.h"
#include "Misc/CString.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace ELogVerbosity
{
	enum Type : uint8;
}

namespace UE
{

/**
 * An output device which writes to a TArray64
 */
class FArray64OutputDevice : public FOutputDevice
{
public:

	explicit FArray64OutputDevice(const TCHAR* Prefix = nullptr)
	{
		if (Prefix)
		{
			Data.Append(Prefix, FCString::Strlen(Prefix));
		}
		Data.Add(0); // null terminator

		bAutoEmitLineTerminator = false;
	}

	virtual void Serialize(const TCHAR* InData, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		TCHAR NullTerminator = Data.Pop(EAllowShrinking::No);
		check(NullTerminator == 0);

		// note FCString::Strlen returns int32
		Data.Append(InData, FCString::Strlen(InData));

		if (bAutoEmitLineTerminator)
		{
			Data.Append(LINE_TERMINATOR, FCString::Strlen(LINE_TERMINATOR));
		}

		Data.Add(0); // null terminator
	}

	const TArray64<TCHAR>& GetData() const
	{
		return Data;
	}

	// convert the FArray64OutputDevice into FString ; if the data is bigger than int32 size, the move is not possible and empty string is returned
	//	this is Move semantics ; may be destructive of the TArray64
	// this should not be used in new code; this is for compatibility with old code that used FStringOutputDevice
	FString MoveToStringIfPossible()
	{
		if (Data.Num() >= MAX_int32)
		{
			// FString has int32 size
			return FString();
		}

		check(Data.Num() > 0); // always has null terminator at minimum

		// first move TArray64 to TArray then to FString :

		if (Data.Max() > MAX_int32)
		{
			// make sure allocation fits in int32
			Data.Shrink();
		}
		TArray<TCHAR> Data32(MoveTemp(Data));

		// requires UE_STRING_STORAGE_IS_TARRAY : (see StealBufferFromStringAsArray)
		FString Ret;
		Ret.GetCharArray() = MoveTemp(Data32);

		return Ret;
	}

private:
	// Data includes null terminator, so string len is Data.Num()-1
	TArray64<TCHAR> Data;

};

} // namespace UE
