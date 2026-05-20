// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPythonAdditionalPaths.h"

#include "Containers/DirectoryTree.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FPythonAdditionalPaths final : public IPythonAdditionalPaths
{
public:
	static FPythonAdditionalPaths& Get();

	virtual bool AddAdditionalPath(const FString& Path, const FName Owner = NAME_None, const FString& MountPointRoot = FString()) override;
	virtual bool RemoveAdditionalPath(const FString& Path, const FName Owner = NAME_None) override;
	virtual bool RemoveAdditionalPaths(const FName Owner) override;
	virtual void GetAdditionalPaths(TArray<FString>& OutPaths) const override;
	virtual bool GetAdditionalPaths(const FName Owner, TArray<FString>& OutPaths) const override;
	virtual bool TryConvertFilenameToAdditionalPathMountPoint(FStringView Filename, FString& OutMountPoint) const override;
	virtual bool TryConvertFilenameToAdditionalPathMountPoint(FStringView Filename, FStringBuilderBase& OutMountPoint) const override;

private:
	bool TryConvertFilenameToAdditionalPathMountPointImpl(FStringView Filename, TFunctionRef<void(FStringView MountPointRoot, FStringView RemainingPath)> StringBuilder) const;

	struct FAdditionalPath
	{
		FString AbsolutePath;
		FString MountPointRoot;
	};
	using FAdditionalPathPtr = TSharedPtr<FAdditionalPath>;

	TMap<FName, TArray<FAdditionalPathPtr>> AdditionalPathsByOwner;
	TDirectoryTree<FAdditionalPathPtr> AdditionalPathsToMountPoints;
};
