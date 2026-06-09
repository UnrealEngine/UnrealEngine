// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	RemoteObjectCore.cpp: Core module Remote Object utility functions.
=============================================================================*/

#include "UObject/RemoteObjectCore.h"

#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"

const TCHAR* EnumToString(EResidence InResidence)
{
	switch (InResidence)
	{
	case EResidence::Local:
		return TEXT("Local");
	case EResidence::LocalNotReady:
		return TEXT("LocalNotReady");
	case EResidence::Remote:
		return TEXT("Remote");
	default:
		checkf(false, TEXT("EnumToString: Unknown EResidence"));
		break;
	};
	return TEXT("");
}

bool EnumFromString(const TCHAR* InText, EResidence& OutEnum)
{
	if (FCString::Stricmp(InText, TEXT("Local")) == 0)
	{
		OutEnum = EResidence::Local;
	}
	else if (FCString::Stricmp(InText, TEXT("LocalNotReady")) == 0)
	{
		OutEnum = EResidence::LocalNotReady;
	}
	else if (FCString::Stricmp(InText, TEXT("Remote")) == 0)
	{
		OutEnum = EResidence::Remote;
	}
	else
	{
		return false;
	}
	return true;
}