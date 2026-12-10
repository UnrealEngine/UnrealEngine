// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertPackageValidation.h"

#include "ConcertWorkspaceData.h"
#include "Internationalization/Text.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "UObject/NameTypes.h"

namespace UE::ConcertSyncCore::PackageValidation
{
	namespace Private
	{
		static bool HasParentDirectorySegment(const FString& Path)
		{
			TArray<FString> Segments;
			Path.ParseIntoArray(Segments, TEXT("/"), /*InCullEmpty*/true);
			for (const FString& Segment : Segments)
			{
				if (Segment == TEXT(".."))
				{
					return true;
				}
			}
			return false;
		}

		static void SetReason(FString* OutReason, FString&& Reason)
		{
			if (OutReason)
			{
				// The reason quotes remote values, so escape control characters to keep them from forging log lines.
				Reason.ReplaceCharWithEscapedCharInline();
				*OutReason = MoveTemp(Reason);
			}
		}
	}

	bool IsValidRemotePackageName(FName PackageName, FString* OutReason)
	{
		if (PackageName.IsNone())
		{
			Private::SetReason(OutReason, TEXT("package name is not set"));
			return false;
		}

		const FString PackageNameString = PackageName.ToString();
		FText GrammarReason;
		if (!FPackageName::IsValidTextForLongPackageName(PackageNameString, &GrammarReason))
		{
			Private::SetReason(OutReason, FString::Printf(TEXT("package name '%s' is not a valid long package name: %s"), *PackageNameString, *GrammarReason.ToString()));
			return false;
		}

		// The grammar accepts a bare root such as "/Game", which would resolve to the content directory itself rather than to a package in it.
		if (PackageNameString.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, /*StartPosition*/1) == INDEX_NONE)
		{
			Private::SetReason(OutReason, FString::Printf(TEXT("package name '%s' has no name below its root"), *PackageNameString));
			return false;
		}

		// The grammar already rejects '.', but a traversal check must not depend on the invalid character set staying that way.
		if (Private::HasParentDirectorySegment(PackageNameString.Replace(TEXT("\\"), TEXT("/"))))
		{
			Private::SetReason(OutReason, FString::Printf(TEXT("package name '%s' contains a '..' segment"), *PackageNameString));
			return false;
		}

		return true;
	}

	bool IsValidRemotePackageInfo(const FConcertPackageInfo& PackageInfo, FString* OutReason)
	{
		if (PackageInfo.PackageUpdateType >= EConcertPackageUpdateType::Count)
		{
			Private::SetReason(OutReason, FString::Printf(TEXT("package update type %d is out of range"), static_cast<int32>(PackageInfo.PackageUpdateType)));
			return false;
		}

		if (!IsValidRemotePackageName(PackageInfo.PackageName, OutReason))
		{
			return false;
		}

		if (!PackageInfo.NewPackageName.IsNone() && !IsValidRemotePackageName(PackageInfo.NewPackageName, OutReason))
		{
			return false;
		}

		// IsPackageExtension is not used because it also accepts the extension without its leading dot.
		const FString& Extension = PackageInfo.PackageFileExtension;
		if (!Extension.IsEmpty()
			&& !Extension.Equals(FPackageName::GetAssetPackageExtension(), ESearchCase::CaseSensitive)
			&& !Extension.Equals(FPackageName::GetMapPackageExtension(), ESearchCase::CaseSensitive))
		{
			Private::SetReason(OutReason, FString::Printf(TEXT("package file extension '%s' is not allowed for package '%s'"), *Extension, *PackageInfo.PackageName.ToString()));
			return false;
		}

		return true;
	}

	bool IsPathUnderDirectory(const FString& Path, const FString& Directory)
	{
		if (Path.IsEmpty() || Directory.IsEmpty())
		{
			return false;
		}

#if !PLATFORM_WINDOWS
		// ConvertRelativePathToFull turns '\' into '/', but the filesystem here treats it as an ordinary character, so
		// "<Directory>/a\b/../../x" would look contained after normalization while really resolving to "<Directory>/../x".
		if (Path.Contains(TEXT("\\")))
		{
			return false;
		}
#endif

		const FString FullPath = FPaths::ConvertRelativePathToFull(Path);
		const FString FullDirectory = FPaths::ConvertRelativePathToFull(Directory);

		// ConvertRelativePathToFull leaves '..' in place when it cannot collapse it, and the prefix compare in
		// IsUnderDirectory would then accept "<Directory>/../../outside".
		if (Private::HasParentDirectorySegment(FullPath) || Private::HasParentDirectorySegment(FullDirectory))
		{
			return false;
		}

		return FPaths::IsUnderDirectory(FullPath, FullDirectory) && !FPaths::IsSamePath(FullPath, FullDirectory);
	}

	bool TryGetContainedPackageFilename(FName PackageName, const FString& Extension, FString& OutFilename)
	{
		if (!IsValidRemotePackageName(PackageName))
		{
			return false;
		}

		if (Extension.Contains(TEXT("/")) || Extension.Contains(TEXT("\\")) || Extension.Contains(TEXT(":")))
		{
			return false;
		}

		const FString PackageNameString = PackageName.ToString();
		if (!FPackageName::IsValidLongPackageName(PackageNameString))
		{
			return false;
		}

		TStringBuilder<256> MountPointPackageName;
		TStringBuilder<256> MountPointFilePath;
		TStringBuilder<256> RelativePath;
		if (!FPackageName::TryGetMountPointForPath(PackageNameString, MountPointPackageName, MountPointFilePath, RelativePath))
		{
			return false;
		}

		FString Filename;
		if (!FPackageName::TryConvertLongPackageNameToFilename(PackageNameString, Filename, Extension))
		{
			return false;
		}

		if (!IsPathUnderDirectory(Filename, FString(MountPointFilePath.ToView())))
		{
			return false;
		}

		OutFilename = MoveTemp(Filename);
		return true;
	}
}
