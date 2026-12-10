// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/CookInternalsAccess.h"

#include "Algo/Reverse.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookPlatformManager.h"
#include "Cooker/CookRuntimeDependencyCache.h"
#include "Cooker/CookSavePackageContext.h"
#include "Cooker/CookTypes.h"
#include "Cooker/PackageTracker.h"
#include "CookOnTheFlyNetServer.h"
#include "LayeredCookArtifactView.h"

namespace UE::Cook
{

bool FCookInternalsAccess::IsCookFlagSet(const FCookDirector& Cooker, ECookInitializationFlags Flags)
{
	return Cooker.IsCookFlagSet(Flags);
}

bool FCookInternalsAccess::IsDependencyTrackingEnabled(const FCookDirector& Cooker)
{
	return Cooker.bDependencyTrackingEnabled;
}

bool FCookInternalsAccess::IsSkippingSave(const FCookDirector& Cooker)
{
	return Cooker.bSkipSave;
}

FCookByTheBookOptions& FCookInternalsAccess::GetCookByTheBookOptions(const FCookDirector& Cooker)
{
	return *Cooker.CookByTheBookOptions;
}

FPlatformManager& FCookInternalsAccess::GetPlatformManager(const FCookDirector& Cooker)
{
	return *Cooker.PlatformManager;
}

FPackageDatas& FCookInternalsAccess::GetPackageDatas(const FCookDirector& Cooker)
{
	return *Cooker.PackageDatas;
}

FPackageTracker& FCookInternalsAccess::GetPackageTracker(const FCookDirector& Cooker)
{
	return *Cooker.PackageTracker;
}

FRuntimeDependencyCache* FCookInternalsAccess::GetRuntimeDependencyCache(const FCookDirector& Cooker)
{
	return Cooker.RuntimeDependencyCache.Get();
}

FLayeredCookArtifactView* FCookInternalsAccess::GetAllContextArtifactReader(const FCookDirector& Cooker)
{
	return Cooker.AllContextArtifactReader.Get();
}

ICookOnTheFlyNetworkServer& FCookInternalsAccess::GetCookOnTheFlyNetworkServer(const FCookDirector& Cooker)
{
	return *Cooker.CookOnTheFlyNetworkServer;
}

ICookArtifact* FCookInternalsAccess::FindArtifact(const FCookDirector& Cooker, FStringView ArtifactName)
{
	for (const TRefCountPtr<ICookArtifact>& Artifact : Cooker.CookArtifacts)
	{
		if (Artifact->GetArtifactName() == ArtifactName)
		{
			return Artifact;
		}
	}
	return nullptr;
}

void FCookInternalsAccess::AddPollable(FCookDirector& Cooker, TRefCountPtr<FPollable> Pollable)
{
	Cooker.Pollables.Emplace(MoveTemp(Pollable));
}

FConfigFile FCookInternalsAccess::LoadCookSettings(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform, const FString& ArtifactName)
{
	return Cooker.LoadCookSettings(TargetPlatform, ArtifactName);
}

FString FCookInternalsAccess::ConvertToFullSandboxPath(const FCookDirector& Cooker, const FString& FileName, bool bForWrite)
{
	return Cooker.ConvertToFullSandboxPath(FileName, bForWrite);
}

FString FCookInternalsAccess::ConvertToFullSandboxPath(const FCookDirector& Cooker, const FString& FileName, bool bForWrite, const FString& PlatformName)
{
	return Cooker.ConvertToFullSandboxPath(FileName, bForWrite, PlatformName);
}

FString FCookInternalsAccess::GetSandboxDirectory(const FCookDirector& Cooker, const FString& PlatformName)
{
	return Cooker.GetSandboxDirectory(PlatformName);
}

FString FCookInternalsAccess::GetContentDirectoryForDLC(const FCookDirector& Cooker)
{
	return Cooker.GetContentDirectoryForDLC();
}

FString FCookInternalsAccess::GetMetadataDirectory(const FCookDirector& Cooker)
{
	return Cooker.GetMetadataDirectory();
}

ICookedPackageWriter& FCookInternalsAccess::FindOrCreatePackageWriter(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform)
{
	return Cooker.FindOrCreatePackageWriter(TargetPlatform);
}

FCookSavePackageContext& FCookInternalsAccess::FindOrCreateSaveContext(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform)
{
	return Cooker.FindOrCreateSaveContext(TargetPlatform);
}

FCookSavePackageContext* FCookInternalsAccess::FindSaveContext(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform)
{
	return Cooker.FindSaveContext(TargetPlatform);
}

static UE::FMutex GAutoCookArtifactsMutex;
static FAutoCookArtifact* GAutoCookArtifacts = nullptr;

FAutoCookArtifact::FAutoCookArtifact(FCreate InCreate)
	: Create(InCreate)
{
	UE::TUniqueLock Lock(GAutoCookArtifactsMutex);
	LinkHead(GAutoCookArtifacts);
}

FAutoCookArtifact::~FAutoCookArtifact()
{
	UE::TUniqueLock Lock(GAutoCookArtifactsMutex);
	Unlink();
}

void FAutoCookArtifact::RegisterAll(FCookDirector& Cooker)
{
	TArray<FCreate, TInlineAllocator<8>> Creates;
	{
		UE::TUniqueLock Lock(GAutoCookArtifactsMutex);
		for (FAutoCookArtifact::TIterator It(GAutoCookArtifacts); It; It.Next())
		{
			Creates.Add((*It).Create);
		}
	}
	// The list has the newest first.
	Algo::Reverse(Creates);
	for (FCreate Create : Creates)
	{
		Cooker.RegisterArtifact(Create(Cooker));
	}
}

} // namespace UE::Cook
