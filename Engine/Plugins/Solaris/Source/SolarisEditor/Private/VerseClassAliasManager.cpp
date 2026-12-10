// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseClassAliasManager.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserAliasDataSourceModule.h"
#include "ContentBrowserAliasDataSource.h"

#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseStruct.h"
#include "VerseVM/VVMPackageName.h"
#include "SolarisLoadCompilerModule.h"
#include "SolEditorSettings.h"
#include "Containers/VersePath.h"

FVerseClassAliasManager::FVerseClassAliasManager()
{
	if (GEngine && GEngine->IsInitialized())
	{
		OnPostEngineInit();
	}
	else
	{
		FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FVerseClassAliasManager::OnPostEngineInit);
	}

	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	if (AssetRegistry.IsLoadingAssets())
	{
		AssetRegistry.OnFilesLoaded().AddRaw(this, &FVerseClassAliasManager::OnAssetGatherFinished);
	}
	else
	{
		OnAssetGatherFinished();
	}

	FPackageName::OnContentPathDismounted().AddRaw(this, &FVerseClassAliasManager::OnContentPathDismounted);

	ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();
	CompilerModule.OnBuildComplete().AddRaw(this, &FVerseClassAliasManager::OnScriptBuildComplete);
}

FVerseClassAliasManager::~FVerseClassAliasManager()
{
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);

	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->OnFilesLoaded().RemoveAll(this);
	}

	if (!GExitPurge)
	{
		if (FContentBrowserAliasDataSourceModule* AliasDataSourceModule = FModuleManager::GetModulePtr<FContentBrowserAliasDataSourceModule>("ContentBrowserAliasDataSource"))
		{
			if (UContentBrowserAliasDataSource* AliasDataSource = AliasDataSourceModule->TryGetAliasDataSource())
			{
				AliasDataSource->OnRebuildAliases().RemoveAll(this);
			}
		}
	}

	FPackageName::OnContentPathDismounted().RemoveAll(this);

	if (ISolarisLoadCompilerModule::IsLoaded())
	{
		ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();
		CompilerModule.OnBuildComplete().RemoveAll(this);
	}

	RemoveAliases();
}

void FVerseClassAliasManager::SuspendRebuildAliases()
{
	++RebuildAliasesSuspendCount;
}

void FVerseClassAliasManager::ResumeRebuildAliases()
{
	if (!ensureMsgf(RebuildAliasesSuspendCount > 0, TEXT("ResumeRebuildAliases called without a matching SuspendRebuildAliases")))
	{
		return;
	}

	if (--RebuildAliasesSuspendCount == 0 && bRebuildAliasesPending)
	{
		bRebuildAliasesPending = false;
		RebuildAliases();
	}
}

void FVerseClassAliasManager::OnPostEngineInit()
{
	bAwaitingOnPostEngineInit = false;

	// Re-add aliases whenever UContentBrowserAliasDataSource rebuilds all aliases
	if (FContentBrowserAliasDataSourceModule* AliasDataSourceModule = FModuleManager::GetModulePtr<FContentBrowserAliasDataSourceModule>("ContentBrowserAliasDataSource"))
	{
		if (UContentBrowserAliasDataSource* AliasDataSource = AliasDataSourceModule->TryGetAliasDataSource())
		{
			AliasDataSource->OnRebuildAliases().AddRaw(this, &FVerseClassAliasManager::OnContentBrowserAliasDataSourceRebuildAliases);
		}
	}

	RebuildAliases();
}

void FVerseClassAliasManager::OnAssetGatherFinished()
{
	bAwaitingOnAssetGatherFinished = false;

	RebuildAliases();
}


void FVerseClassAliasManager::OnContentPathDismounted(const FString& InAssetPath, const FString& InFilesystemPath)
{
	RebuildAliases();
}

void FVerseClassAliasManager::OnScriptBuildComplete(const TSharedRef<FSolBuildResults>& /*BuildResults*/)
{
	RebuildAliases();
}

void FVerseClassAliasManager::RemoveAliases()
{
	if (AliasedVerseAssets.Num() > 0)
	{
		if (FContentBrowserAliasDataSourceModule* AliasDataSourceModule = FModuleManager::GetModulePtr<FContentBrowserAliasDataSourceModule>("ContentBrowserAliasDataSource"))
		{
			if (UContentBrowserAliasDataSource* AliasDataSource = AliasDataSourceModule->TryGetAliasDataSource())
			{
				for (const FVerseAssetAlias& AliasedVerse: AliasedVerseAssets)
				{
					AliasDataSource->RemoveAlias(AliasedVerse.Get<0>().GetSoftObjectPath(), FVerseClassAliasManager::GetVerseClassAlias(AliasedVerse));
				}
			}
		}
		AliasedVerseAssets.Reset();
	}
}

void FVerseClassAliasManager::OnContentBrowserAliasDataSourceRebuildAliases()
{
	AliasedVerseAssets.Reset();
	RebuildAliases();
}

void FVerseClassAliasManager::RebuildAliases()
{
	if (bAwaitingOnPostEngineInit || bAwaitingOnAssetGatherFinished || IsEngineExitRequested())
	{
		// Skip building aliases during initialization to avoid churn as classes are compiled during module load
		// Also wait until the asset gather has finished to ensure that the asset registry is up-to-date
		return;
	}

	if (RebuildAliasesSuspendCount > 0)
	{
		bRebuildAliasesPending = true;
		return;
	}

	TSet<FVerseAssetAlias> AliasesToRemove(AliasedVerseAssets);
	AliasedVerseAssets.Reset();

	// Gather the list of paths that might contain Verse classes
	// Note: This is non-recursive so won't include VNI classes
	FARFilter VerseClassFilter;
	VerseClassFilter.bRecursivePaths = false;
	VerseClassFilter.bIncludeOnlyOnDiskAssets = false;
	VerseClassFilter.ClassPaths.Add(UVerseClass::StaticClass()->GetClassPathName());
	VerseClassFilter.bRecursiveClasses = false;
	{
		TArray<FString> ContentRootNames;
		FPackageName::QueryRootContentPaths(ContentRootNames, /*bIncludeReadOnlyRoots*/false, /*bWithoutLeadingSlashes*/true, /*bWithoutTrailingSlashes*/true);

		for (const FString& ContentRootName : ContentRootNames)
		{
			const FString VerseRootContent = FString(Verse::Names::GetUPackagePathForContent<TCHAR>(*ContentRootName));
			VerseClassFilter.PackageNames.Add(*VerseRootContent);
		}
	}	

	// Find all the Verse classes that need to be exposed in content browser
	{
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

		FString ParentClassName;
		FString PackageRelativeVersePath;
		AssetRegistry.EnumerateAssets(VerseClassFilter, [this, &ParentClassName, &PackageRelativeVersePath](const FAssetData& VerseClassAsset)
		{
			// NOTE: (yiliang.siew) Do not create aliases for certain types of Verse-related assets that have
			// no relevant use for display in the Content Browser.
			if (VerseClassAsset.FindTag(Verse::InternalCodegenAssetRegistryTagName))
			{
				return true;
			}
			
			if (USolEditorSettings::IsVerseClassAlias(VerseClassAsset))
			{
				PackageRelativeVersePath.Reset();
				VerseClassAsset.GetTagValue(UVerseClass::PackageRelativeVersePathTagName, PackageRelativeVersePath);
				AliasedVerseAssets.Add(FVerseAssetAlias(VerseClassAsset, FPaths::GetPath(PackageRelativeVersePath)));
			}
			return true;
		});
	}

	// Add any new Verse user class aliases, and remove anything that no longer exists
	if (UContentBrowserAliasDataSource* AliasDataSource = FModuleManager::LoadModuleChecked<FContentBrowserAliasDataSourceModule>("ContentBrowserAliasDataSource").TryGetAliasDataSource())
	{
		for (const FVerseAssetAlias& AliasedVerse: AliasedVerseAssets)
		{
			if (AliasesToRemove.Remove(AliasedVerse) == 0)
			{
				/*
				  If this is a Verse class, we must skip primary asset validation since otherwise Verse classes in submodules would
				  have the path to the class embedded in the package name itself.
				  i.e. `/MyProjectH/_Verse/SubModule-hello_world_device3` would fail to match against the asset name, which is
				  just `hello_world_device3` and would fail the primary asset check and thus fail to show up in the Content Browser.
				*/
				AliasDataSource->AddAlias(AliasedVerse.Get<0>(), FVerseClassAliasManager::GetVerseClassAlias(AliasedVerse), /*bInIsFromMetaData*/false, /*bSkipPrimaryAssetValidation*/ true);
			}
		}

		for (const FVerseAssetAlias& AliasToRemove : AliasesToRemove)
		{
			AliasDataSource->RemoveAlias(AliasToRemove.Get<0>().GetSoftObjectPath(), FVerseClassAliasManager::GetVerseClassAlias(AliasToRemove));
		}
	}
}

FName FVerseClassAliasManager::GetVerseClassAlias(const FVerseAssetAlias& AliasVerse)
{
	const FAssetData& AssetData = AliasVerse.Get<0>();
	const FString& FolderName = AliasVerse.Get<1>();
	TCHAR AssetNameBuffer[NAME_SIZE];
	FStringView AssetName = FStringView(AssetNameBuffer, AssetData.AssetName.GetPlainNameString(AssetNameBuffer));

	FNameBuilder AliasPath(AssetData.PackagePath);
	if (!FolderName.IsEmpty())
	{
		// Remove the mangled module name from the asset name.
		bool bRemovedPath = false;
		if (FolderName.Len() + 1 < AssetName.Len())
		{
			int32 MatchingIndex = 0;
			for (; MatchingIndex < FolderName.Len(); ++MatchingIndex)
			{
				TCHAR FolderChar = FolderName[MatchingIndex];
				TCHAR AssetChar = AssetName[MatchingIndex];
				if (FolderChar == TEXT('/'))
				{
					if (AssetChar == TEXT('_') || AssetChar == TEXT('-'))
					{
						AssetChar = '/';
					}
				}
				if (FolderChar != AssetChar)
				{
					break;
				}
			}
			if (MatchingIndex == FolderName.Len())
			{
				TCHAR AssetChar = AssetName[MatchingIndex];
				if (AssetChar == TEXT('_') || AssetChar == TEXT('-'))
				{
					AssetName.RightChopInline(MatchingIndex + 1);
					bRemovedPath = true;
				}
			}
		}
		ensureMsgf(bRemovedPath, TEXT("Unexpected Verse class name"));

		AliasPath.Append(TEXT("/"));
		AliasPath.Append(FolderName);
	}
	AliasPath.Append(TEXT("/"));
	AliasPath.Append(AssetName);

	return FName(AliasPath);
}
