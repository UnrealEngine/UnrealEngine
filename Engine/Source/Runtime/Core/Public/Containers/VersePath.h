// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VersePath.h: A type which holds a VersePath
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "VersePathFwd.h"

class FOutputDevice;
class UObject;

// Reflection of FVersePath, generated from its mirror in CoreUObject's NoExportTypes.h, which reads PathString.
struct Z_Construct_UScriptStruct_FVersePath_Statics;

struct UE::Core::FVersePath
{
	friend struct ::Z_Construct_UScriptStruct_FVersePath_Statics;

	friend bool operator==(const FVersePath& Lhs, const FVersePath& Rhs);
	friend bool operator!=(const FVersePath& Lhs, const FVersePath& Rhs);

	friend FArchive& operator<<(FArchive& Ar, FVersePath& VersePath);

public:
	[[nodiscard]] FVersePath() = default;
	[[nodiscard]] FVersePath(FVersePath&&) = default;
	[[nodiscard]] FVersePath(const FVersePath&) = default;
	FVersePath& operator=(FVersePath&&) = default;
	FVersePath& operator=(const FVersePath&) = default;
	~FVersePath() = default;

	[[nodiscard]] const TCHAR* operator*() const
	{
		return *PathString;
	}

	[[nodiscard]] bool IsValid() const
	{
		return !PathString.IsEmpty();
	}

	[[nodiscard]] explicit operator bool() const
	{
		return !PathString.IsEmpty();
	}

	/**
	 * Lexicographically tests how this Verse path compares to the Other given Verse path. The Verse domain compares
	 * case-insensitively and the rest of the path compares case-sensitively.
	 *
	 * @param Other The Verse path to test against
	 * @return 0 if equal, negative if less than, positive if greater than
	 */
	[[nodiscard]] CORE_API int32 Compare(const FVersePath& Other) const;

	/**
	 * Tests whether this Verse path is a base Verse path of Other. The Verse domain compares case-insensitively and the
	 * rest of the path compares case-sensitively.
	 *
	 * Examples:
	 * "/domain1/path1", "/domain1/path1" -> true, ""
	 * "/domain1/path1", "/domain1/path1/leaf" -> true, "leaf"
	 * "/domain1/path1", "/domain1/path1/path2/leaf" -> true, "path2/leaf"
	 * "/domain1/path1", "/domain1/path2/leaf" -> false, ""
	 * "/domain1/path1", "/domain2/path1/leaf" -> false, ""
	 *
	 * @param Other The Verse path to test against
	 * @param OutLeafPath The path segment of Other that is relative to this Verse path, ommiting the leading '/'. Empty if the two Verse paths are equal
	 * @return true if Other is relative or equal to this Verse path
	 */
	[[nodiscard]] CORE_API bool IsBaseOf(const FVersePath& Other, FStringView* OutLeafPath = nullptr) const;

	[[nodiscard]] const FString& ToString() const &
	{
		return PathString;
	}

	[[nodiscard]] FString ToString() &&
	{
		return MoveTemp(PathString);
	}

	[[nodiscard]] FStringView AsStringView() const
	{
		return PathString;
	}

	[[nodiscard]] FText AsText() const &
	{
		return FText::AsCultureInvariant(AsStringView());
	}

	[[nodiscard]] FText AsText() &&
	{
		return FText::AsCultureInvariant(MoveTemp(PathString));
	}

	[[nodiscard]] CORE_API FString GetVerseDomain() const;

	[[nodiscard]] CORE_API FStringView GetVerseDomainAsStringView() const;

	[[nodiscard]] FString GetPathExceptVerseDomain() const
	{
		FStringView VerseDomain = GetVerseDomainAsStringView();
		return PathString.RightChop(VerseDomain.Len()+1);
	}

	/**
	 * Returns this Verse path as a string suited for use as a key: the Verse domain lowercased, since it compares
	 * case-insensitively, and the rest as is. Verse paths that compare equal give the same key string. Not for display;
	 * use ToString for that.
	 * @see MakeKeyString
	 */
	[[nodiscard]] FString ToKeyString() const
	{
		return MakeKeyString(PathString);
	}

	/**
	 * Returns the key string of a Verse path held as a string: the Verse domain, everything between the leading slash and
	 * the next one, lowercased, and the rest as is. Path is not checked against the Verse path grammar; a string that
	 * does not start with a slash is returned unchanged.
	 * @see ToKeyString
	 */
	[[nodiscard]] CORE_API static FString MakeKeyString(FStringView Path);

	CORE_API static bool TryMake(FVersePath& OutPath, const TCHAR* Path, FText* OutErrorMessage = nullptr);
	CORE_API static bool TryMake(FVersePath& OutPath, FStringView Path, FText* OutErrorMessage = nullptr);
	CORE_API static bool TryMake(FVersePath& OutPath, const FString& Path, FText* OutErrorMessage = nullptr);
	CORE_API static bool TryMake(FVersePath& OutPath, FString&& Path, FText* OutErrorMessage = nullptr);

	[[nodiscard]] CORE_API static bool IsValidFullPath(const TCHAR* String, FText* OutErrorMessage = nullptr);
	[[nodiscard]] CORE_API static bool IsValidFullPath(const TCHAR* String, int32 Len, FText* OutErrorMessage = nullptr);
	[[nodiscard]] CORE_API static bool IsValidDomain(const TCHAR* String, FText* OutErrorMessage = nullptr);
	[[nodiscard]] CORE_API static bool IsValidDomain(const TCHAR* String, int32 Len, FText* OutErrorMessage = nullptr);
	[[nodiscard]] CORE_API static bool IsValidSubpath(const TCHAR* String, FText* OutErrorMessage = nullptr);
	[[nodiscard]] CORE_API static bool IsValidSubpath(const TCHAR* String, int32 Len, FText* OutErrorMessage = nullptr);
	[[nodiscard]] CORE_API static bool IsValidIdent(const TCHAR* String, FText* OutErrorMessage = nullptr, const FText* IdentTermReplacement = nullptr);
	[[nodiscard]] CORE_API static bool IsValidIdent(const TCHAR* String, int32 Len, FText* OutErrorMessage = nullptr, const FText* IdentTermReplacement = nullptr);

	/**
	 * Exports this Verse path as property text: the path itself, or nothing when this holds no path. With PPF_Delimited,
	 * as for array elements, a path that holds none exports as "" so that it stays distinct from no element.
	 * @see ImportTextItem
	 */
	CORE_API bool ExportTextItem(FString& ValueStr, const FVersePath& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;

	/**
	 * Imports a Verse path from property text, quoted or not; empty text imports a Verse path that holds no path.
	 * @return false, leaving this Verse path unchanged and logging the reason to ErrorText, if the text does not follow
	 *         the Verse path grammar or opens a quote it does not close.
	 * @see ExportTextItem
	 */
	CORE_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);

private:
	// The path as given to TryMake, Verse domain case included. Comparison and hashing ignore the Verse domain's case.
	FString PathString;
};

/** Ignores the Verse domain's case like Compare and GetTypeHash, so equal Verse paths hash equally. Reflection compares with it too. */
[[nodiscard]] UE_FORCEINLINE_HINT bool UE::Core::operator==(const FVersePath& Lhs, const FVersePath& Rhs)
{
	return Lhs.PathString.Len() == Rhs.PathString.Len() && Lhs.Compare(Rhs) == 0;
}

[[nodiscard]] UE_FORCEINLINE_HINT bool UE::Core::operator!=(const FVersePath& Lhs, const FVersePath& Rhs)
{
	return !(Lhs == Rhs);
}

UE_FORCEINLINE_HINT FArchive& UE::Core::operator<<(FArchive& Ar, FVersePath& VersePath)
{
	return Ar << VersePath.PathString;
}
