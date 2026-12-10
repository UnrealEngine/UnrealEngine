// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoreSourceControlSubmittable.h"
#include "LoreSourceControlUtils.h"
#include "Algo/AnyOf.h"
#include "HAL/IConsoleManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Misc/CoreDelegates.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeRWLock.h"
#include "Modules/ModuleManager.h"
#include "SourceControlHelpers.h"

namespace
{

static const TCHAR* EnableAllFilesCVarName = TEXT("RevisionControl.ChoosePackagesToCheckIn.EnableAllFiles");

static ISourceControlModule* TryGetSourceControlModule()
{
	return FModuleManager::GetModulePtr<ISourceControlModule>("SourceControl");
}

}

FLoreSourceControlSubmittable::FLoreSourceControlSubmittable()
{
	EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FLoreSourceControlSubmittable::OnEnginePreExit);

	if (ISourceControlModule* SourceControlModule = TryGetSourceControlModule())
	{
		ProviderChangedHandle = SourceControlModule->RegisterProviderChanged(FSourceControlProviderChanged::FDelegate::CreateRaw(this, &FLoreSourceControlSubmittable::OnProviderChanged));
		ProjectsChangedHandle = SourceControlModule->OnCustomProjectsChanged().AddRaw(this, &FLoreSourceControlSubmittable::OnProjectsChanged);
	}

	ContentPathMountedHandle = FPackageName::OnContentPathMounted().AddRaw(this, &FLoreSourceControlSubmittable::OnContentPathChanged);
	ContentPathDismountedHandle = FPackageName::OnContentPathDismounted().AddRaw(this, &FLoreSourceControlSubmittable::OnContentPathChanged);

	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(EnableAllFilesCVarName))
	{
		CVarChangedHandle = CVar->OnChangedDelegate().AddRaw(this, &FLoreSourceControlSubmittable::OnCVarChanged);
		bAllFilesEnabled = CVar->GetBool();
	}

	Refresh();
}

FLoreSourceControlSubmittable::~FLoreSourceControlSubmittable()
{
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(EnableAllFilesCVarName))
	{
		CVar->OnChangedDelegate().Remove(CVarChangedHandle);
	}

	FPackageName::OnContentPathDismounted().Remove(ContentPathDismountedHandle);
	FPackageName::OnContentPathMounted().Remove(ContentPathMountedHandle);

	if (ISourceControlModule* SourceControlModule = TryGetSourceControlModule())
	{
		SourceControlModule->OnCustomProjectsChanged().Remove(ProjectsChangedHandle);
		SourceControlModule->UnregisterProviderChanged(ProviderChangedHandle);
	}

	FCoreDelegates::OnEnginePreExit.Remove(EnginePreExitHandle);
}

bool FLoreSourceControlSubmittable::IsFileSubmittable(const FString& InFile) const
{
	if (bAllFilesEnabled)
	{
		// UEFN style.
		// All files are shown in the 'Submit Files' dialog.

		return LoreSourceControlUtils::IsUnderSourceControlLocation(InFile);
	}
	else
	{
		FReadScopeLock ScopedLock(Lock);

		// UE style.
		// Not all files are shown in the 'Submit Files' dialog:
		// - /Content (uasset/umap)
		// - /Config (ini)
		// - <project>.uproject

		const FString Extension = FPaths::GetExtension(InFile);

		// Packages.
		if (FPackageName::IsPackageExtension(*Extension) || FPackageName::IsTextPackageExtension(*Extension))
		{
			const bool bIsUnderPackageRoot = Algo::AnyOf(PackageRoots,
				[&InFile](const FString& PackageRoot)
				{
					return FPathViews::IsParentPathOf(PackageRoot, InFile);
				}
			);

			FString PackageName;
			return bIsUnderPackageRoot && FPackageName::TryConvertFilenameToLongPackageName(InFile, PackageName);
		}

		// Project file(s).
		if (!ProjectFile.IsEmpty())
		{
			if (FPaths::IsSamePath(InFile, ProjectFile))
			{
				return true;
			}
		}

		// Config file(s).
		if (!ConfigDir.IsEmpty())
		{
			if (FPathViews::IsParentPathOf(ConfigDir, InFile) && Extension == TEXT("ini"))
			{
				// User config files are not intended to be under source control.
				const FString Filename = FPaths::GetCleanFilename(InFile);
				return Filename != TEXT("DefaultEditorPerProjectUserSettings.ini") && !Filename.StartsWith(TEXT("User"));
			}
		}

		return false;
	}
}

void FLoreSourceControlSubmittable::OnEnginePreExit()
{
	Refresh();
}

void FLoreSourceControlSubmittable::OnProviderChanged(ISourceControlProvider& InOldProvider, ISourceControlProvider& InNewProvider)
{
	RequestRefresh();
}

void FLoreSourceControlSubmittable::OnProjectsChanged()
{
	RequestRefresh();
}

void FLoreSourceControlSubmittable::OnContentPathChanged(const FString& InAssetPath, const FString& InContentPath)
{
	RequestRefresh();
}

void FLoreSourceControlSubmittable::OnCVarChanged(IConsoleVariable* InConsoleVariable)
{
	bAllFilesEnabled = InConsoleVariable->GetBool();
}

void FLoreSourceControlSubmittable::RequestRefresh()
{
	// The engine doesn't enforce it, but providers, projects, mounts and console variables all change on the game thread in practice.
	if (ensure(IsInGameThread()))
	{
		Refresh();
	}
}

void FLoreSourceControlSubmittable::Refresh()
{
	check(IsInGameThread());

	TArray<FString> NewPackageRoots;
	FString NewProjectFile;
	FString NewConfigDir;

	if (!IsEngineExitRequested())
	{
		NewPackageRoots = SourceControlHelpers::GetSourceControlLocations(/*bContentOnly*/true);
		NewProjectFile = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
		NewConfigDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectConfigDir());
	}

	Lock.WriteLock();
	{
		PackageRoots = MoveTemp(NewPackageRoots);
		ProjectFile = MoveTemp(NewProjectFile);
		ConfigDir = MoveTemp(NewConfigDir);
	}
	Lock.WriteUnlock();
}
