// Copyright Epic Games, Inc. All Rights Reserved.

#include "PythonAdditionalPaths.h"

#include "CoreGlobals.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"

#include "PyGIL.h"
#include "PyUtil.h"

FPythonAdditionalPaths& FPythonAdditionalPaths::Get()
{
	static FPythonAdditionalPaths Instance;
	return Instance;
}

bool FPythonAdditionalPaths::AddAdditionalPath(const FString& Path, const FName Owner, const FString& MountPointRoot)
{
	check(IsInGameThread());

#if WITH_PYTHON
	if (FPaths::IsRelative(Path))
	{
		return false;
	}

	if (!MountPointRoot.IsEmpty() && !FPackageName::IsValidLongPackageName(MountPointRoot))
	{
		// This has to be a valid package path, as we may try and create a UPackage there via PyUtil::GetGeneratedTypeOuterAndName
		return false;
	}

	FString NormalizedPath = Path;
	FPaths::NormalizeFilename(NormalizedPath);
	FPaths::CollapseRelativeDirectories(NormalizedPath);

	bool bAddedPath = false;
	{
		FPyScopedGIL GIL;
		bAddedPath = PyUtil::AddSystemPath(NormalizedPath);
	}

	if (bAddedPath)
	{
		FAdditionalPathPtr AdditionalPath = MakeShared<FAdditionalPath>();
		AdditionalPath->AbsolutePath = MoveTemp(NormalizedPath);
		AdditionalPath->MountPointRoot = MountPointRoot;

		if (!AdditionalPath->MountPointRoot.IsEmpty())
		{
			AdditionalPathsToMountPoints.FindOrAdd(AdditionalPath->AbsolutePath) = AdditionalPath;
		}
		AdditionalPathsByOwner.FindOrAdd(Owner).Add(MoveTemp(AdditionalPath));
		return true;
	}
#endif	// WITH_PYTHON

	return false;
}

bool FPythonAdditionalPaths::RemoveAdditionalPath(const FString& Path, const FName Owner)
{
	check(IsInGameThread());

#if WITH_PYTHON
	if (FPaths::IsRelative(Path))
	{
		return false;
	}

	if (TArray<FAdditionalPathPtr>* AdditionalPathsForOwner = AdditionalPathsByOwner.Find(Owner))
	{
		FString NormalizedPath = Path;
		FPaths::NormalizeFilename(NormalizedPath);
		FPaths::CollapseRelativeDirectories(NormalizedPath);

		if (int32 AdditionalPathIndex = AdditionalPathsForOwner->IndexOfByPredicate([&NormalizedPath](const FAdditionalPathPtr& AdditionalPath) { return AdditionalPath->AbsolutePath == NormalizedPath; });
			AdditionalPathIndex != INDEX_NONE)
		{
			{
				FPyScopedGIL GIL;
				PyUtil::RemoveSystemPath(NormalizedPath);
			}
			AdditionalPathsForOwner->RemoveAt(AdditionalPathIndex);
			if (AdditionalPathsForOwner->IsEmpty())
			{
				AdditionalPathsByOwner.Remove(Owner);
			}
			AdditionalPathsToMountPoints.Remove(NormalizedPath);
			return true;
		}
	}
#endif	// WITH_PYTHON

	return false;
}

bool FPythonAdditionalPaths::RemoveAdditionalPaths(const FName Owner)
{
	check(IsInGameThread());

#if WITH_PYTHON
	if (const TArray<FAdditionalPathPtr>* AdditionalPathsForOwner = AdditionalPathsByOwner.Find(Owner))
	{
		{
			FPyScopedGIL GIL;
			for (const FAdditionalPathPtr& AdditionalPath : *AdditionalPathsForOwner)
			{
				PyUtil::RemoveSystemPath(AdditionalPath->AbsolutePath);
			}
		}
		for (const FAdditionalPathPtr& AdditionalPath : *AdditionalPathsForOwner)
		{
			AdditionalPathsToMountPoints.Remove(AdditionalPath->AbsolutePath);
		}
		AdditionalPathsByOwner.Remove(Owner);
		return true;
	}
#endif	// WITH_PYTHON

	return false;
}

void FPythonAdditionalPaths::GetAdditionalPaths(TArray<FString>& OutPaths) const
{
	check(IsInGameThread());

#if WITH_PYTHON
	for (const TTuple<FName, TArray<FAdditionalPathPtr>>& OwnerAndPathsPair : AdditionalPathsByOwner)
	{
		for (const FAdditionalPathPtr& AdditionalPath : OwnerAndPathsPair.Value)
		{
			OutPaths.Add(AdditionalPath->AbsolutePath);
		}
	}
#endif	// WITH_PYTHON
}

bool FPythonAdditionalPaths::GetAdditionalPaths(const FName Owner, TArray<FString>& OutPaths) const
{
	check(IsInGameThread());

#if WITH_PYTHON
	if (const TArray<FAdditionalPathPtr>* AdditionalPathsForOwner = AdditionalPathsByOwner.Find(Owner))
	{
		for (const FAdditionalPathPtr& AdditionalPath : *AdditionalPathsForOwner)
		{
			OutPaths.Add(AdditionalPath->AbsolutePath);
		}
		return true;
	}
#endif	// WITH_PYTHON

	return false;
}

bool FPythonAdditionalPaths::TryConvertFilenameToAdditionalPathMountPoint(FStringView Filename, FString& OutMountPoint) const
{
	return TryConvertFilenameToAdditionalPathMountPointImpl(Filename, 
		[&OutMountPoint](FStringView MountPointRoot, FStringView RemainingPath)
		{
			OutMountPoint += MountPointRoot;
			OutMountPoint /= RemainingPath;
		});
}

bool FPythonAdditionalPaths::TryConvertFilenameToAdditionalPathMountPoint(FStringView Filename, FStringBuilderBase& OutMountPoint) const
{
	return TryConvertFilenameToAdditionalPathMountPointImpl(Filename, 
		[&OutMountPoint](FStringView MountPointRoot, FStringView RemainingPath)
		{
			OutMountPoint += MountPointRoot;
			FPathViews::AppendPath(OutMountPoint, RemainingPath);
		});
}

bool FPythonAdditionalPaths::TryConvertFilenameToAdditionalPathMountPointImpl(FStringView Filename, TFunctionRef<void(FStringView MountPointRoot, FStringView RemainingPath)> StringBuilder) const
{
	check(IsInGameThread());

#if WITH_PYTHON
	if (FPathViews::IsRelativePath(Filename))
	{
		return false;
	}

	FString NormalizedFilename = FString(Filename);
	FPaths::NormalizeFilename(NormalizedFilename);
	FPaths::CollapseRelativeDirectories(NormalizedFilename);

	// Do not strip the extension from paths with an empty pathname; if we do the caller can't tell the difference between /Path/.ext and /Path/
	FStringView SearchName = NormalizedFilename;
	{
		FStringView SplitOutPath;
		FStringView SplitOutName;
		FStringView SplitOutExtension;
		FPathViews::Split(SearchName, SplitOutPath, SplitOutName, SplitOutExtension);

		if (!SplitOutName.IsEmpty() || SplitOutExtension.IsEmpty())
		{
			SearchName = FStringView(SplitOutPath.GetData(), UE_PTRDIFF_TO_INT32(SplitOutName.GetData() + SplitOutName.Len() - SplitOutPath.GetData()));
		}
	}

	// Find the best mount point for the given path
	const FAdditionalPathPtr* AdditionalPathPtr = AdditionalPathsToMountPoints.FindClosestValue(SearchName);
	if (!AdditionalPathPtr || !AdditionalPathPtr->IsValid() || (*AdditionalPathPtr)->AbsolutePath.IsEmpty())
	{
		return false;
	}

	if (FStringView RemainingPath;
		FPathViews::TryMakeChildPathRelativeTo(SearchName, (*AdditionalPathPtr)->AbsolutePath, RemainingPath))
	{
		StringBuilder((*AdditionalPathPtr)->MountPointRoot, RemainingPath);
		return true;
	}
#endif	// WITH_PYTHON

	return false;
}
