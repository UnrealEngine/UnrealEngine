// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if USE_USD_SDK

#include "UsdPregen/pregen.h"

#include "UsdIncludesStart.h"
#include "pxr/pxr.h"
#include "UsdIncludesEnd.h"

#include <string>
#include <memory>
#include <vector>

#define PREGEN_API USDPREGENCORE_API

PREGEN_NAMESPACE_OPEN_SCOPE

class ExtAssetDefinition;
class Manifest;
class TargetUid;

struct ManifestPayload;
struct ManifestLoadResult;
struct ManifestSaveResult;

using StorageInterfaceRefPtr = std::shared_ptr<class StorageInterface>;

/// \class StorageInterface
///
/// Abstract interface used to persist manifest data generated during
/// asset discovery and target generation.
///
/// Implementations define how serialized manifest payloads are stored
/// and retrieved for a given `TargetUid`. Storage backends may use the
/// filesystem, databases, remote services, or any other persistence
/// mechanism.
///
/// In addition to manifest persistence, this interface also controls how
/// generated Unreal assets are placed within the Unreal Engine Content
/// Browser (virtual filesystem). Implementations therefore define both:
///
///	  • the storage format and persistence strategy for manifest payloads
///	  • the naming and package layout for generated UAssets
///
/// StorageInterface is intentionally stateless with respect to traversal.
/// Each request operates independently based solely on the supplied target
/// identifier.
class StorageInterface
{
public:

	PREGEN_API virtual ~StorageInterface();

	/// Load the serialized manifest payload associated with a target.
	///
	/// Returns:
	///		Loaded	     - manifest payload was successfully loaded
	///		DoesNotExist - a manifest does not exist for the target
	///		Error	     - an IO or validation failure occurred
	///
	/// When the status is `Loaded`, the returned result will contain the
	/// serialized payload.
	[[nodiscard]]
	PREGEN_API virtual ManifestLoadResult
	LoadManifestPayload(const TargetUid& targetUid) = 0;

	/// Store the serialized manifest payload for a target.
	///
	/// Implementations decide what "store" means: filesystem-backed plugins
	/// typically write the payload synchronously to disk, while UObject-based
	/// plugins may instead create an in-memory UAsset to be saved later.
	///
	/// Returns:
	///		Saved	 - manifest payload was successfully stored
	///		NotSaved - storage was intentionally skipped
	///		Error    - an IO or validation failure occurred
	[[nodiscard]]
	PREGEN_API virtual ManifestSaveResult
	StoreManifestPayload(const TargetUid& targetUid,
						 const ManifestPayload& payload) = 0;

	/// Make a previously-stored manifest durable (write it to its final
	/// destination) for implementations where there's a distinction between
	/// that and just "storing" the manifest.
	///
	/// Returns:
	///		Saved	 - manifest was made durable
	///		NotSaved - nothing to persist (already durable, or never stored)
	///		Error    - an IO or validation failure occurred
	[[nodiscard]]
	PREGEN_API virtual ManifestSaveResult
	PersistManifestPayload(const TargetUid& targetUid);

	/// Serialize an in-memory Manifest into a payload suitable for storage.
	///
	[[nodiscard]]
	PREGEN_API virtual ManifestPayload
	SerializeManifest(const Manifest& manifest) = 0;

	/// Deserialize a payload into an in-memory Manifest instance.
	///
	[[nodiscard]]
	PREGEN_API virtual Manifest
	DeserializeManifestPayload(const ManifestPayload& payload) = 0;

	/// Generate the name for a UAsset created from a discovered asset.
	///
	/// Implementations may derive names from the asset definition hierarchy,
	/// the asset identifier, and the requested Unreal asset type.
	PREGEN_API virtual std::string
	GetNameForUAsset(const TargetUid& targetUid,
					 const std::vector<const ExtAssetDefinition*>& definitions,
		             const std::string& assetType) = 0;

	/// Generate the package sub-path used when creating a UAsset.
	///
	/// The returned path is typically relative to a project content root
	/// and determines where the asset will appear within the Unreal Engine
	/// Content Browser.
	PREGEN_API virtual std::string
	GetPackageSubPathForUAsset(const TargetUid& targetUid,
		                       const std::vector<const ExtAssetDefinition*>& definitions,
							   const std::string& assetType) = 0;

	/// Determine the storage path for the manifest of `targetUid`.
	///
	/// The format of the returned path is plugin-specific (filesystem path,
	/// Unreal Engine package name, etc.) and is opaque to the framework.
	/// This method is the seam plugins override to control where manifests
	/// are stored
	PREGEN_API virtual std::string
	GetPathForManifest(const TargetUid& targetUid) = 0;
};

PREGEN_NAMESPACE_CLOSE_SCOPE

#undef PREGEN_API

#endif // USE_USD_SDK
