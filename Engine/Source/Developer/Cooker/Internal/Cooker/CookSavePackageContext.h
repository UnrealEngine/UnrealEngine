// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Cooker/BaseGameAssetRegistry.h"
#include "Interfaces/IPluginManager.h"
#include "Serialization/PackageWriter.h"
#include "Templates/SharedPointer.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "UObject/SavePackage.h"

class ITargetPlatform;
class UCookOnTheFlyServer;
namespace UE::Cook { class FDeterminismManager; }
namespace UE::Cook { class ICookArtifactView; }

namespace UE::Cook
{

/**
 * Context data passed into SavePackage for a given TargetPlatform. Constant across packages, and internal
 * to the cooker.
 */
struct FCookSavePackageContext
{
	FCookSavePackageContext(const ITargetPlatform* InTargetPlatform, TSharedPtr<ICookArtifactView> InCookArtifactReader,
		ICookedPackageWriter* InPackageWriter, FStringView InWriterDebugName, FSavePackageSettings InSettings,
		TUniquePtr<FDeterminismManager>&& InDeterminismManager);
	~FCookSavePackageContext();

	/** Read PackageWriter's capabilities, plus other settings from COTFS, into PackageWriterCapabilities. */
	void RefreshCapabilities(const UCookOnTheFlyServer& COTFS);

	FSavePackageContext SaveContext;
	FString WriterDebugName;
	TSharedPtr<ICookArtifactView> ArtifactReader;
	ICookedPackageWriter* PackageWriter;
	ICookedPackageWriter::FCookCapabilities PackageWriterCapabilities;
	TUniquePtr<FDeterminismManager> DeterminismManager;
	TSet<IPlugin*> EnabledPlugins;
	/**
	 * RefCount Pointers to the EnabledPlugins. We pass them to external API as a TSet of raw pointers,
	 * but need to keep them referenced.
	 */
	TArray<TSharedRef<IPlugin>> EnabledPluginRefPtrs;
	TRefCountPtr<FBaseGameAssetRegistry> BaseGameAssetRegistry;
};

} // namespace UE::Cook
