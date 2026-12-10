// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/LocKeyFuncs.h"
#include "Templates/SharedPointer.h"

class FLocMetadataObject;
class FLocTextHelper;
class ILocFileNotifies;
struct FManifestContext;

/**
 * The localization record file (<Target>.locrecord) is a JSON file next to each manifest that records the data gathered about the texts of
 * the manifest that the manifest itself doesn't keep. It's versioned (FormatVersion) and organized in sections, so that it can hold more kinds
 * of data over time: a reader skips the sections it doesn't know, so adding a section doesn't need a new format version, while changing what
 * an existing section means does.
 *
 * Its "Sites" section records every Site of each text of the manifest: the package or file that a gather step gathered it from. The manifest
 * only keeps one source location per text (the first one gathered), so an incremental gather (-IncrementalGather) uses the Sites to tell, for
 * each text of the previous manifest, whether any of the packages and files that have it is unchanged: then the text is kept, otherwise it
 * comes from what was gathered again, or it's dropped.
 * It records an external package (eg, an external actor) with its outermost package (eg, its world), which is the package its text is named
 * under, so that the text of a deleted external package is dropped even though its outermost package didn't change, and with the path of
 * its object (eg, the actor), which its text is named under in the manifest, so that the text of one external object can be told apart.
 *
 * {
 *     "FormatVersion": 1,
 *     "Sites": {
 *         "Packages": [
 *             { "Path": "/Game/Map", "TextIds": [ { "Namespace": "...", "Key": "..." } ] },
 *             { "Path": "/Game/Map", "ExternalPath": "/Game/__ExternalActors__/Map/0/AB/CDEF", "ObjectPath": "/Game/Map.Map:PersistentLevel.Actor", "TextIds": [ ... ] }
 *         ],
 *         "Files": [
 *             { "Path": "Source/Module/Private/File.cpp", "TextIds": [ ... ] },
 *             { "Path": "Content/Localization/StringTable.csv", "Unresolved": true, "TextIds": [ ... ] }
 *         ]
 *     }
 * }
 *
 * Note: The file is written as a whole (see FTextSites::Save), so whatever writes it must write every section it has.
 */
namespace UE::GatherText
{
	/**
	 * A text of the manifest, as the manifest finds a context (see FManifestEntry::FindContext): its namespace, key and key metadata.
	 * Note: The platform isn't part of it, as it isn't part of the manifest's either: a text gathered for several platforms is one context, made
	 * platform agnostic (see FManifestEntry::MergeContextPlatformInfo). Incremental gathers also gather targets that split their platform data in
	 * full (see UGatherTextCommandlet::DecideIncrementalGather), so the merge by Site never sees a platform; if they didn't, the merge would need
	 * to work out the platform of the contexts it keeps from their Sites (whose paths name the platform).
	 */
	struct FManifestTextId
	{
		FLocKey Namespace;
		FLocKey Key;
		/** Only set when the context has key metadata */
		TSharedPtr<FLocMetadataObject> KeyMetadata;

		FManifestTextId() = default;
		FManifestTextId(const FLocKey& InNamespace, const FManifestContext& InContext);

		bool operator==(const FManifestTextId& InOther) const;

		friend uint32 GetTypeHash(const FManifestTextId& InTextId)
		{
			// The key metadata is rare, so it isn't hashed (operator== still compares it)
			return HashCombineFast(GetTypeHash(InTextId.Namespace), GetTypeHash(InTextId.Key));
		}
	};

	/** The package or file that a gather step gathered a text from */
	struct FTextSite
	{
		enum class EType : uint8
		{
			/** An asset: Path is the long package name of its outermost package, and ExternalPath that of its external package, if it has one */
			Package,
			/** A source, ini or Verse file: Path is the file path as the gather step wrote it (relative to its GatheredSourceBasePath) */
			File,
			/**
			 * A file path without a location, which may not be relative to GatheredSourceBasePath (eg, a string table imported from a file,
			 * which is relative to a content directory): Path is the path as written, as it can't be resolved
			 */
			UnresolvedFile,
		};

		EType Type = EType::Package;
		FString Path;
		FString ExternalPath;

		/**
		 * For an external package: the path of its object (eg, /Game/Map.Map:PersistentLevel.Actor for an external actor), which its text is
		 * named under in the manifest (eg, /Game/Map.Map:PersistentLevel.Actor.Component.Text), if it's known.
		 * It isn't part of the Site's identity, as the external package gives it.
		 */
		FString ObjectPath;

		/** The package or file that the incremental gather checks for changes: the external package of an asset if it has one */
		const FString& GetOwnerPath() const
		{
			return ExternalPath.IsEmpty() ? Path : ExternalPath;
		}

		/** Note: Paths compare case-insensitively, as packages and files are found; the object path isn't compared (see ObjectPath) */
		bool operator==(const FTextSite& InOther) const
		{
			return Type == InOther.Type && Path.Equals(InOther.Path, ESearchCase::IgnoreCase) && ExternalPath.Equals(InOther.ExternalPath, ESearchCase::IgnoreCase);
		}

		friend uint32 GetTypeHash(const FTextSite& InSite)
		{
			// FString hashes case-insensitively
			return HashCombineFast(HashCombineFast(::GetTypeHash(InSite.Type), GetTypeHash(InSite.Path)), GetTypeHash(InSite.ExternalPath));
		}
	};

	/**
	 * Get the Site of a text from its source location, for the gather steps whose source location names it: an asset object path (eg,
	 * /Mount/Path/Package.Object:SubObject.Property, optionally followed by " [Script Bytecode]") gives its package (the asset step gives the
	 * external package of its text itself, as the object path only names the outermost package), and a file path followed by a location (a line
	 * number, eg, Source/Module/Private/File.cpp(42), or a range, eg, Content/File.verse(12,5,12,30)) gives its file. A file path without a
	 * location gives an unresolved file (see FTextSite::EType::UnresolvedFile).
	 * @return False if the source location is empty, or isn't one that a gather step writes.
	 */
	bool GetSourceLocationSite(const FString& InSourceLocation, FTextSite& OutSite);

	/** Get the absolute, normalized path of a file Site's path, which is relative to the given base path (the GatheredSourceBasePath) */
	FString ResolveSiteFilePath(const FString& InSitePath, const FString& InSourceBasePath);

	/**
	 * Get the path of a file Site from the file's path, as the gather steps write it in source locations: relative to the given base path (the
	 * GatheredSourceBasePath) with FPaths::MakePathRelativeTo (see ResolveSiteFilePath, which reverses it).
	 */
	FString MakeSiteFilePath(const FString& InFilename, const FString& InSourceBasePath);

	/** Get the path of the localization record file that goes next to the given manifest */
	FString GetLocRecordPath(const FString& InDestinationPath, const FString& InManifestName);

	/**
	 * The Sites of the texts of a manifest, as the gather steps record them while adding their text to the manifest.
	 * Note: Like FLocTextHelper::AddSourceText, adding isn't thread-safe: the gather steps add from one thread at a time.
	 */
	class FTextSites
	{
	public:
		/** Record that the given Site has the given text */
		void Add(const FTextSite& InSite, const FManifestTextId& InTextId);

		/** Record that the given Site has the given texts */
		void Append(const FTextSite& InSite, const TSet<FManifestTextId>& InTextIds);

		/**
		 * Record the Site of the given text, from its source location (see GetSourceLocationSite).
		 * @return False, recording nothing, if its source location doesn't give its Site.
		 */
		bool AddFromSourceLocation(const FLocKey& InNamespace, const FManifestContext& InContext);

		/** Keep only the texts that are in the given manifest, without its dependencies (eg, after FLocTextHelper::TrimManifest), and the Sites that still have texts */
		void KeepManifestTexts(const FLocTextHelper& InManifestHelper);

		const TMap<FTextSite, TSet<FManifestTextId>>& GetSites() const
		{
			return Sites;
		}

		bool IsEmpty() const
		{
			return Sites.IsEmpty();
		}

		/**
		 * Load the Sites section of the localization record file, replacing what this records.
		 * @return False (with the reason, and recording nothing) if the file is missing, can't be read, or is from another format version.
		 */
		bool Load(const FString& InLocRecordPath, FString& OutReason);

		/**
		 * Save the localization record file with these Sites, sorted so that the same Sites always give the same file. It's only written if its content changed, and goes
		 * through the given notifies (eg, to check it out or mark it for add).
		 * @return False if it couldn't be written.
		 */
		bool Save(const FString& InLocRecordPath, const TSharedPtr<ILocFileNotifies>& InLocFileNotifies) const;

	private:
		TMap<FTextSite, TSet<FManifestTextId>> Sites;
	};
}
