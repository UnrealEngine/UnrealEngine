// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CString.h"
#include "Containers/Array.h"
#include "Misc/OutputDevice.h"


namespace ELogVerbosity
{
	enum Type : uint8;
}

/**
 * An output device which writes to a TArray64
 */

class FArray64OutputDevice : public FOutputDevice
{
public:

	FArray64OutputDevice(const TCHAR* Prefix = nullptr)
	{
		if ( Prefix )
		{
			Data.Append(Prefix,FCString::Strlen(Prefix));
		}
		Data.Add(0); // null terminator

		bAutoEmitLineTerminator = false;
	}

	virtual void Serialize(const TCHAR* InData, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		TCHAR old_null = Data.Pop(EAllowShrinking::No); // null terminator
		check( old_null == 0 );

		// note FCString::Strlen returns int32
		Data.Append(InData,FCString::Strlen(InData));

		if (bAutoEmitLineTerminator)
		{
			Data.Append(LINE_TERMINATOR,FCString::Strlen(LINE_TERMINATOR));
		}

		Data.Add(0); // null terminator
	}

	const TArray64<TCHAR> & GetData() const
	{
		return Data;
	}

public:
	// Data includes null terminator, so string len is Data.Num()-1
	TArray64<TCHAR> Data;

};
