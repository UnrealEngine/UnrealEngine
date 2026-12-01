// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookServerAccess.h"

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

bool FCookServerAccess::IsCookFlagSet(const UCookOnTheFlyServer& Server, ECookInitializationFlags Flags)
{
	return Server.IsCookFlagSet(Flags);
}

bool FCookServerAccess::IsDependencyTrackingEnabled(const UCookOnTheFlyServer& Server)
{
	return Server.bDependencyTrackingEnabled;
}

bool FCookServerAccess::IsSkippingSave(const UCookOnTheFlyServer& Server)
{
	return Server.bSkipSave;
}

FCookByTheBookOptions& FCookServerAccess::GetCookByTheBookOptions(const UCookOnTheFlyServer& Server)
{
	return *Server.CookByTheBookOptions;
}

FPlatformManager& FCookServerAccess::GetPlatformManager(const UCookOnTheFlyServer& Server)
{
	return *Server.PlatformManager;
}

FPackageDatas& FCookServerAccess::GetPackageDatas(const UCookOnTheFlyServer& Server)
{
	return *Server.PackageDatas;
}

FPackageTracker& FCookServerAccess::GetPackageTracker(const UCookOnTheFlyServer& Server)
{
	return *Server.PackageTracker;
}

FRuntimeDependencyCache* FCookServerAccess::GetRuntimeDependencyCache(const UCookOnTheFlyServer& Server)
{
	return Server.RuntimeDependencyCache.Get();
}

FLayeredCookArtifactView* FCookServerAccess::GetAllContextArtifactReader(const UCookOnTheFlyServer& Server)
{
	return Server.AllContextArtifactReader.Get();
}

ICookOnTheFlyNetworkServer& FCookServerAccess::GetCookOnTheFlyNetworkServer(const UCookOnTheFlyServer& Server)
{
	return *Server.CookOnTheFlyNetworkServer;
}

ICookArtifact* FCookServerAccess::FindArtifact(const UCookOnTheFlyServer& Server, FStringView ArtifactName)
{
	for (const TRefCountPtr<ICookArtifact>& Artifact : Server.CookArtifacts)
	{
		if (Artifact->GetArtifactName() == ArtifactName)
		{
			return Artifact;
		}
	}
	return nullptr;
}

void FCookServerAccess::AddPollable(UCookOnTheFlyServer& Server, TRefCountPtr<FPollable> Pollable)
{
	Server.Pollables.Emplace(MoveTemp(Pollable));
}

FConfigFile FCookServerAccess::LoadCookSettings(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform, const FString& ArtifactName)
{
	return Server.LoadCookSettings(TargetPlatform, ArtifactName);
}

FString FCookServerAccess::ConvertToFullSandboxPath(const UCookOnTheFlyServer& Server, const FString& FileName, bool bForWrite)
{
	return Server.ConvertToFullSandboxPath(FileName, bForWrite);
}

FString FCookServerAccess::ConvertToFullSandboxPath(const UCookOnTheFlyServer& Server, const FString& FileName, bool bForWrite, const FString& PlatformName)
{
	return Server.ConvertToFullSandboxPath(FileName, bForWrite, PlatformName);
}

FString FCookServerAccess::GetSandboxDirectory(const UCookOnTheFlyServer& Server, const FString& PlatformName)
{
	return Server.GetSandboxDirectory(PlatformName);
}

FString FCookServerAccess::GetContentDirectoryForDLC(const UCookOnTheFlyServer& Server)
{
	return Server.GetContentDirectoryForDLC();
}

FString FCookServerAccess::GetMetadataDirectory(const UCookOnTheFlyServer& Server)
{
	return Server.GetMetadataDirectory();
}

ICookedPackageWriter& FCookServerAccess::FindOrCreatePackageWriter(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform)
{
	return Server.FindOrCreatePackageWriter(TargetPlatform);
}

FCookSavePackageContext& FCookServerAccess::FindOrCreateSaveContext(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform)
{
	return Server.FindOrCreateSaveContext(TargetPlatform);
}

FCookSavePackageContext* FCookServerAccess::FindSaveContext(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform)
{
	return Server.FindSaveContext(TargetPlatform);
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

void FAutoCookArtifact::RegisterAll(UCookOnTheFlyServer& Server)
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
		Server.RegisterArtifact(Create(Server));
	}
}

} // namespace UE::Cook
