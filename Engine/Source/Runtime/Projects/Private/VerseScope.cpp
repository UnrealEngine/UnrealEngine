// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseScope.h"

TOptional<EVerseScope::Type> EVerseScope::FromString(const TCHAR* Text)
{
	if (!FCString::Stricmp(Text, TEXT("PublicAPI")))
	{
		return { EVerseScope::PublicAPI };
	}
	else if (!FCString::Stricmp(Text, TEXT("InternalAPI")))
	{
		return { EVerseScope::InternalAPI };
	}
	else if (!FCString::Stricmp(Text, TEXT("PublicUser")))
	{
		return { EVerseScope::PublicUser };
	}
	else if (!FCString::Stricmp(Text, TEXT("InternalUser")))
	{
		return { EVerseScope::InternalUser };
	}
	else
	{
		return {};
	}
}

const TCHAR* EVerseScope::ToString(const Type Value)
{
	switch (Value)
	{
	case PublicAPI:    return TEXT("PublicAPI");
	case InternalAPI:  return TEXT("InternalAPI");
	case PublicUser:   return TEXT("PublicUser");
	case InternalUser: return TEXT("InternalUser");
	default:
		ensure(false);
		return TEXT("<unknown>");
	}
}

TOptional<EVerseAssetAccessSpecifier::Type> EVerseAssetAccessSpecifier::FromString(const TCHAR* Text)
{
	if (!FCString::Stricmp(Text, TEXT("Private")))
	{
		return { EVerseAssetAccessSpecifier::Private };
	}
	else if (!FCString::Stricmp(Text, TEXT("EpicInternal")))
	{
		return { EVerseAssetAccessSpecifier::EpicInternal };
	}
	else
	{
		return {};
	}
}

const TCHAR* EVerseAssetAccessSpecifier::ToString(const Type Value)
{
	switch (Value)
	{
	case Private: return TEXT("Private");
	case EpicInternal:  return TEXT("EpicInternal");
	default:
		ensure(false);
		return TEXT("<unknown>");
	}
}
