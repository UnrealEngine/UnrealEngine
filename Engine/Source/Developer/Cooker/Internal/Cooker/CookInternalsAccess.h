// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/List.h"
#include "Containers/StringView.h"
#include "Cooker/CookArtifact.h"
#include "Cooker/CookDirector.h"
#include "Templates/RefCounting.h"

#define UE_API COOKER_API

namespace UE::Cook
{

/**
 * What a cooker of one kind of content (shaders today) may reach of the cook server beyond its public interface.
 * It is the only friend such a module gets: add what a new content cooker needs here instead of befriending its classes.
 */
class FCookInternalsAccess
{
public:
	using FPollable = FCookDirector::FPollable;

	UE_API static bool IsCookFlagSet(const FCookDirector& Cooker, ECookInitializationFlags Flags);
	UE_API static bool IsDependencyTrackingEnabled(const FCookDirector& Cooker);
	UE_API static bool IsSkippingSave(const FCookDirector& Cooker);

	UE_API static FCookByTheBookOptions& GetCookByTheBookOptions(const FCookDirector& Cooker);
	UE_API static FPlatformManager& GetPlatformManager(const FCookDirector& Cooker);
	UE_API static FPackageDatas& GetPackageDatas(const FCookDirector& Cooker);
	UE_API static FPackageTracker& GetPackageTracker(const FCookDirector& Cooker);
	/** Null when the cook does not cache runtime dependencies. */
	UE_API static FRuntimeDependencyCache* GetRuntimeDependencyCache(const FCookDirector& Cooker);
	UE_API static FLayeredCookArtifactView* GetAllContextArtifactReader(const FCookDirector& Cooker);
	/** Valid in cook on the fly only. */
	UE_API static ICookOnTheFlyNetworkServer& GetCookOnTheFlyNetworkServer(const FCookDirector& Cooker);

	/** The artifact that is registered with the server under the name, or null. */
	UE_API static ICookArtifact* FindArtifact(const FCookDirector& Cooker, FStringView ArtifactName);

	/** Adds a pollable to the tick schedule of the server. Valid during ICookArtifact::AddPollables. */
	UE_API static void AddPollable(FCookDirector& Cooker, TRefCountPtr<FPollable> Pollable);

	UE_API static FConfigFile LoadCookSettings(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform, const FString& ArtifactName);
	UE_API static FString ConvertToFullSandboxPath(const FCookDirector& Cooker, const FString& FileName, bool bForWrite = false);
	UE_API static FString ConvertToFullSandboxPath(const FCookDirector& Cooker, const FString& FileName, bool bForWrite, const FString& PlatformName);
	UE_API static FString GetSandboxDirectory(const FCookDirector& Cooker, const FString& PlatformName);
	UE_API static FString GetContentDirectoryForDLC(const FCookDirector& Cooker);
	UE_API static FString GetMetadataDirectory(const FCookDirector& Cooker);

	UE_API static ICookedPackageWriter& FindOrCreatePackageWriter(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform);
	UE_API static FCookSavePackageContext& FindOrCreateSaveContext(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform);
	UE_API static FCookSavePackageContext* FindSaveContext(FCookDirector& Cooker, const ITargetPlatform* TargetPlatform);
};

/**
 * An artifact that every cook server creates and registers when it is initialized, after its own artifacts and in
 * the order the modules registered them. A module that cooks a kind of content has a static one.
 */
struct FAutoCookArtifact : TIntrusiveLinkedList<FAutoCookArtifact>
{
	using FCreate = TRefCountPtr<ICookArtifact> (*)(FCookDirector& Cooker);

	UE_API explicit FAutoCookArtifact(FCreate InCreate);
	UE_API ~FAutoCookArtifact();

	FAutoCookArtifact(const FAutoCookArtifact&) = delete;
	FAutoCookArtifact& operator=(const FAutoCookArtifact&) = delete;

	static void RegisterAll(FCookDirector& Cooker);

	FCreate Create;
};

} // namespace UE::Cook

#undef UE_API
