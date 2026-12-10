// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/Utf8String.h"
#include "HAL/Platform.h"
#include "IO/PackageId.h"

#define UE_API VERSEIOSTOREGRAPH_API

namespace UE::Verse::IoStore
{

/**
 * Newtype of a fully qualified Verse function path, for use in Verse's IO Store Reference-Only Package integration.
 *
 * While this (currently) imitates Verse's GetDecoratedName, it is an independent implementation so that changes to
 * GetDecoratedName don't break inter-module references.
 *
 * Not heap-safe.  Keeps the string-views it's constructed with.
 *
 * Takes TCHAR rather than UTF-8 views: both parts arrive in other forms (an FName, a uLang string) and need converting
 * anyway, and UTF-16 lets the normalizing window stay on code point boundaries cheaply (see
 * VisitFullyQualifiedNormalizedPath).  The ID is still the hash of the UTF-8 encoding of the canonical form.
 */
class UE_API FReferenceId
{
	FStringView VPackageName;
	FStringView DecoratedName;

public:
	FReferenceId(FStringView InVersePackageName, FStringView InDecoratedName)
		: VPackageName(InVersePackageName)
		, DecoratedName(InDecoratedName)
	{
	}

	FStringView GetVPackageName() const
	{
		return VPackageName;
	}

	FStringView GetDecoratedName() const
	{
		return DecoratedName;
	}

	/**
	 * Derives a token-FPackageId from a Verse function's path (an asset-usage node's key, "MyModule.Foo" not
	 * "verse://.../MyModule/Foo").
	 */
	FPackageId CalculateReferenceOnlyPackageId() const;

	void AppendTo(FUtf8StringBuilderBase& Out) const;

	FUtf8String ToString() const;
};

} // namespace UE::Verse::IoStore

template <typename CharType>
TStringBuilderBase<CharType>& operator<<(TStringBuilderBase<CharType>& Builder, const UE::Verse::IoStore::FReferenceId& Path);
extern template UE_API FUtf8StringBuilderBase& operator<<(FUtf8StringBuilderBase& Builder, const UE::Verse::IoStore::FReferenceId& Path);
extern template UE_API FStringBuilderBase& operator<<(FStringBuilderBase& Builder, const UE::Verse::IoStore::FReferenceId& Path);

#undef UE_API
