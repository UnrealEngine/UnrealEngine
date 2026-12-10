// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffAssetLoading.h"

#include "DiffUtils.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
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
	UObject* LoadAssetFromLocalFile(const FString& SourceFile, const FPackagePath& OriginalPackagePath, const UClass& AssetClass)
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
		UObject* Asset = Package ? Package->FindAssetInPackage() : nullptr;
		if (Asset == nullptr || !Asset->IsA(&AssetClass))
		{
			UE_LOGF(LogNiagaraEditor, Error, "'%ls' does not contain a %ls", *SourceFile, *AssetClass.GetName());
			// A package that did load may still read from its files, so those wait for the next session's cleanup.
			if (Package == nullptr)
			{
				DeleteFiles(CopiedFiles);
			}
			return nullptr;
		}
		return Asset;
	}
}

namespace UE::Niagara::Diff
{
	UObject* LoadAssetCopy(const FSoftObjectPath& AssetPath, const UClass& AssetClass)
	{
		const FString PackageName = AssetPath.GetLongPackageName();
		FPackagePath OriginalPackagePath;
		if (!FPackageName::IsValidLongPackageName(PackageName) || !FPackageName::DoesPackageExist(FPackagePath::FromPackageNameChecked(PackageName), &OriginalPackagePath))
		{
			UE_LOGF(LogNiagaraEditor, Error, "Package '%ls' does not exist", *PackageName);
			return nullptr;
		}
		return NiagaraDiffAssetLoadingPrivate::LoadAssetFromLocalFile(OriginalPackagePath.GetLocalFullPath(), OriginalPackagePath, AssetClass);
	}

	UObject* LoadAssetFromFile(const FString& FilePath, const UClass& AssetClass)
	{
		if (!IFileManager::Get().FileExists(*FilePath))
		{
			UE_LOGF(LogNiagaraEditor, Error, "File '%ls' does not exist", *FilePath);
			return nullptr;
		}
		return NiagaraDiffAssetLoadingPrivate::LoadAssetFromLocalFile(FPaths::ConvertRelativePathToFull(FilePath), FPackagePath(), AssetClass);
	}

	UNiagaraSystem* LoadSystemCopy(const FSoftObjectPath& SystemPath)
	{
		return CastChecked<UNiagaraSystem>(LoadAssetCopy(SystemPath, *UNiagaraSystem::StaticClass()), ECastCheckedType::NullAllowed);
	}

	UNiagaraSystem* LoadSystemFromFile(const FString& FilePath)
	{
		return CastChecked<UNiagaraSystem>(LoadAssetFromFile(FilePath, *UNiagaraSystem::StaticClass()), ECastCheckedType::NullAllowed);
	}

	UNiagaraScript* LoadScriptCopy(const FSoftObjectPath& ScriptPath)
	{
		return CastChecked<UNiagaraScript>(LoadAssetCopy(ScriptPath, *UNiagaraScript::StaticClass()), ECastCheckedType::NullAllowed);
	}

	UNiagaraScript* LoadScriptFromFile(const FString& FilePath)
	{
		return CastChecked<UNiagaraScript>(LoadAssetFromFile(FilePath, *UNiagaraScript::StaticClass()), ECastCheckedType::NullAllowed);
	}

	UNiagaraEmitter* LoadEmitterCopy(const FSoftObjectPath& EmitterPath)
	{
		return CastChecked<UNiagaraEmitter>(LoadAssetCopy(EmitterPath, *UNiagaraEmitter::StaticClass()), ECastCheckedType::NullAllowed);
	}

	UNiagaraEmitter* LoadEmitterFromFile(const FString& FilePath)
	{
		return CastChecked<UNiagaraEmitter>(LoadAssetFromFile(FilePath, *UNiagaraEmitter::StaticClass()), ECastCheckedType::NullAllowed);
	}
}
