// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/List.h"
#include "Containers/StringView.h"
#include "Cooker/CookArtifact.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "Templates/RefCounting.h"

#define UE_API COOKER_API

namespace UE::Cook
{

/**
 * What a cooker of one kind of content (shaders today) may reach of the cook server beyond its public interface.
 * It is the only friend such a module gets: add what a new content cooker needs here instead of befriending its classes.
 */
class FCookServerAccess
{
public:
	using FPollable = UCookOnTheFlyServer::FPollable;

	UE_API static bool IsCookFlagSet(const UCookOnTheFlyServer& Server, ECookInitializationFlags Flags);
	UE_API static bool UsesLegacyBuildDependencies(const UCookOnTheFlyServer& Server);
	UE_API static bool IsSkippingSave(const UCookOnTheFlyServer& Server);

	UE_API static FCookByTheBookOptions& GetCookByTheBookOptions(const UCookOnTheFlyServer& Server);
	UE_API static FPlatformManager& GetPlatformManager(const UCookOnTheFlyServer& Server);
	UE_API static FPackageDatas& GetPackageDatas(const UCookOnTheFlyServer& Server);
	UE_API static FPackageTracker& GetPackageTracker(const UCookOnTheFlyServer& Server);
	/** Null when the cook does not cache runtime dependencies. */
	UE_API static FRuntimeDependencyCache* GetRuntimeDependencyCache(const UCookOnTheFlyServer& Server);
	UE_API static FLayeredCookArtifactView* GetAllContextArtifactReader(const UCookOnTheFlyServer& Server);
	/** Valid in cook on the fly only. */
	UE_API static ICookOnTheFlyNetworkServer& GetCookOnTheFlyNetworkServer(const UCookOnTheFlyServer& Server);

	/** The artifact that is registered with the server under the name, or null. */
	UE_API static ICookArtifact* FindArtifact(const UCookOnTheFlyServer& Server, FStringView ArtifactName);

	/** Adds a pollable to the tick schedule of the server. Valid during ICookArtifact::AddPollables. */
	UE_API static void AddPollable(UCookOnTheFlyServer& Server, TRefCountPtr<FPollable> Pollable);

	UE_API static FConfigFile LoadCookSettings(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform, const FString& ArtifactName);
	UE_API static FString ConvertToFullSandboxPath(const UCookOnTheFlyServer& Server, const FString& FileName, bool bForWrite = false);
	UE_API static FString ConvertToFullSandboxPath(const UCookOnTheFlyServer& Server, const FString& FileName, bool bForWrite, const FString& PlatformName);
	UE_API static FString GetSandboxDirectory(const UCookOnTheFlyServer& Server, const FString& PlatformName);
	UE_API static FString GetContentDirectoryForDLC(const UCookOnTheFlyServer& Server);
	UE_API static FString GetMetadataDirectory(const UCookOnTheFlyServer& Server);

	UE_API static ICookedPackageWriter& FindOrCreatePackageWriter(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform);
	UE_API static FCookSavePackageContext& FindOrCreateSaveContext(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform);
	UE_API static FCookSavePackageContext* FindSaveContext(UCookOnTheFlyServer& Server, const ITargetPlatform* TargetPlatform);
};

/**
 * An artifact that every cook server creates and registers when it is initialized, after its own artifacts and in
 * the order the modules registered them. A module that cooks a kind of content has a static one.
 */
struct FAutoCookArtifact : TIntrusiveLinkedList<FAutoCookArtifact>
{
	using FCreate = TRefCountPtr<ICookArtifact> (*)(UCookOnTheFlyServer& Server);

	UE_API explicit FAutoCookArtifact(FCreate InCreate);
	UE_API ~FAutoCookArtifact();

	FAutoCookArtifact(const FAutoCookArtifact&) = delete;
	FAutoCookArtifact& operator=(const FAutoCookArtifact&) = delete;

	static void RegisterAll(UCookOnTheFlyServer& Server);

	FCreate Create;
};

} // namespace UE::Cook

#undef UE_API
