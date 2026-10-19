// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diff/NiagaraDiffAssetLoading.h"

#include "DiffUtils.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "NiagaraEditorModule.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"

namespace NiagaraDiffAssetLoadingPrivate
{
	/** Copies of loaded packages can still be read from, so earlier sessions' copies are removed the first time this one needs the directory. */
	const FString& GetCopyDirectory()
	{
		static const FString CopyDirectory = []()
		{
			const FString Directory = FPaths::DiffDir() / TEXT("Niagara");
			IFileManager::Get().DeleteDirectory(*Directory, false, true);
			IFileManager::Get().MakeDirectory(*Directory, true);
			return Directory;
		}();
		return CopyDirectory;
	}

	void DeleteFiles(const TArray<FString>& Files)
	{
		for (const FString& File : Files)
		{
			IFileManager::Get().Delete(*File, false, false, true);
		}
	}

	/** Copies the file into the diff directory so it can be loaded as a temp package alongside the original. */
	UNiagaraSystem* LoadSystemFromLocalFile(const FString& SourceFile, const FPackagePath& OriginalPackagePath)
	{
		FString SafeBaseName = FPaths::GetBaseFilename(SourceFile) + TEXT("-");
		for (const TCHAR InvalidChar : FString(TEXT("#(){}[]. ")))
		{
			SafeBaseName.ReplaceCharInline(InvalidChar, TEXT('-'));
		}

		const FString TempFile = FPaths::ConvertRelativePathToFull(FPaths::CreateTempFilename(*GetCopyDirectory(), *SafeBaseName, *FPaths::GetExtension(SourceFile, true)));

		// Destinations are recorded before copying so a partially written file is cleaned up too.
		TArray<FString> CopiedFiles;
		CopiedFiles.Add(TempFile);
		if (IFileManager::Get().Copy(*TempFile, *SourceFile) != COPY_OK)
		{
			UE_LOGF(LogNiagaraEditor, Error, "Failed to copy '%ls' to '%ls'", *SourceFile, *TempFile);
			DeleteFiles(CopiedFiles);
			return nullptr;
		}

		// Exports and bulk data can live in sidecar files next to the package, which must keep its new base name.
		for (const TCHAR* SidecarExtension : { TEXT(".uexp"), TEXT(".ubulk"), TEXT(".uptnl") })
		{
			const FString SourceSidecar = FPaths::ChangeExtension(SourceFile, SidecarExtension);
			if (!IFileManager::Get().FileExists(*SourceSidecar))
			{
				continue;
			}
			const FString TempSidecar = FPaths::ChangeExtension(TempFile, SidecarExtension);
			CopiedFiles.Add(TempSidecar);
			if (IFileManager::Get().Copy(*TempSidecar, *SourceSidecar) != COPY_OK)
			{
				UE_LOGF(LogNiagaraEditor, Error, "Failed to copy '%ls' to '%ls'", *SourceSidecar, *TempSidecar);
				DeleteFiles(CopiedFiles);
				return nullptr;
			}
		}

		UPackage* Package = DiffUtils::LoadPackageForDiff(FPackagePath::FromLocalPath(TempFile), OriginalPackagePath);
		UNiagaraSystem* System = Package ? Cast<UNiagaraSystem>(Package->FindAssetInPackage()) : nullptr;
		if (System == nullptr)
		{
			UE_LOGF(LogNiagaraEditor, Error, "'%ls' does not contain a Niagara system", *SourceFile);
			// A package that did load may still read from its files, so those wait for the next session's cleanup.
			if (Package == nullptr)
			{
				DeleteFiles(CopiedFiles);
			}
		}
		return System;
	}
}

namespace UE::Niagara::Diff
{
	UNiagaraSystem* LoadSystemCopy(const FSoftObjectPath& SystemPath)
	{
		const FString PackageName = SystemPath.GetLongPackageName();
		FPackagePath OriginalPackagePath;
		if (!FPackageName::IsValidLongPackageName(PackageName) || !FPackageName::DoesPackageExist(FPackagePath::FromPackageNameChecked(PackageName), &OriginalPackagePath))
		{
			UE_LOGF(LogNiagaraEditor, Error, "Package '%ls' does not exist", *PackageName);
			return nullptr;
		}
		return NiagaraDiffAssetLoadingPrivate::LoadSystemFromLocalFile(OriginalPackagePath.GetLocalFullPath(), OriginalPackagePath);
	}

	UNiagaraSystem* LoadSystemFromFile(const FString& FilePath)
	{
		if (!IFileManager::Get().FileExists(*FilePath))
		{
			UE_LOGF(LogNiagaraEditor, Error, "File '%ls' does not exist", *FilePath);
			return nullptr;
		}
		return NiagaraDiffAssetLoadingPrivate::LoadSystemFromLocalFile(FPaths::ConvertRelativePathToFull(FilePath), FPackagePath());
	}
}
