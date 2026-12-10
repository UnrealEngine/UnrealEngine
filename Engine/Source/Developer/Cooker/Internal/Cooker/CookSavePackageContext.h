// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Cooker/BaseGameAssetRegistry.h"
#include "Hash/ShaderHash.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Optional.h"
#include "Serialization/PackageWriter.h"
#include "Templates/SharedPointer.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/SavePackage.h"

class ITargetPlatform;
struct FArchiveCookContext;
namespace UE::Cook { class FCookDirector; }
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

	/** Read PackageWriter's capabilities, plus other settings from Cooker, into PackageWriterCapabilities. */
	void RefreshCapabilities(const FCookDirector& Cooker);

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

/** The save of one package for one platform, as an ICookArtifact sees it. */
struct FCookPackageSave
{
	FCookDirector& Cooker;
	FName PackageName;
	const ITargetPlatform* TargetPlatform;
	ICookedPackageWriter& PackageWriter;
	/** Null outside BeginPackageSave and EndPackageSave. */
	FArchiveCookContext* ArchiveCookContext;
	/** Committed with the package. An incremental cook gets them back for the keys it fetches. */
	TArray<IPackageWriter::FCommitAttachmentInfo, TInlineAllocator<1>>& Attachments;
	/** Set by the artifact that reports the shader maps of the package to the package writer. */
	TOptional<TArray<FShaderHash>>& ShaderMapHashes;
};

} // namespace UE::Cook
