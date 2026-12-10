// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataStorage/Handles.h"

#include "Containers/UnrealString.h"
#include "Misc/CString.h"

bool FTedsTableHandle::ExportTextItem(
	FString& ValueStr, const FTedsTableHandle& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const
{
	ValueStr += LexToString(TableHandle);
	return true;
}

bool FTedsTableHandle::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	const TCHAR* End = Buffer;
	while (FChar::IsDigit(*End))
	{
		++End;
	}
	const bool bImported = End != Buffer;
	if (bImported)
	{
		TableHandle = FCString::Strtoui64(Buffer, nullptr, 10);
		Buffer = End;
	}
	return bImported;
}
