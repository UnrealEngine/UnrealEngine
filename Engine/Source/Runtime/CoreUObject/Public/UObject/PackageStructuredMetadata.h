// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class FArchive;
class FLinkerLoad;
class UObject;
class UPackage;
class UScriptStruct;

/** Editor-only structs that exports add to their package header at save (UObject::GetPackageStructuredMetadata), read back by FReader. */
namespace UE::PackageStructuredMetadata
{

class FBuilder;
struct FEntry;
struct FIndex;
struct FPackageSource;

/**
 * Reads a package's structured metadata without loading anything; references to objects not in memory read as null. Open from an
 * FLinkerLoad or with OpenReader (AssetRegistry/PackageStructuredMetadataReader.h). Use from one thread at a time, on an archive
 * that is not in error.
 */
class FReader
{
public:
	struct FEntryInfo
	{
		/** Full path of the contributing export. */
		FSoftObjectPath ObjectPath;
		/** The payload's struct as saved. */
		FTopLevelAssetPath StructPath;
		/** StructPath after redirects; null if it no longer exists. */
		const UScriptStruct* Struct = nullptr;
	};

	COREUOBJECT_API FReader();
	COREUOBJECT_API ~FReader();
	UE_NONCOPYABLE(FReader);

	/** Opens the package Linker loads. The linker must outlive the reader and be idle while it reads. False if the data is corrupt. */
	COREUOBJECT_API bool Open(FLinkerLoad& Linker);

	/** Opens from the parts of an opened package (FPackageSource is internal). False if the data is corrupt or the package name is unknown. */
	COREUOBJECT_API bool Open(const FPackageSource& Source);

	/** The entries, in export order. */
	TConstArrayView<FEntryInfo> GetEntries() const
	{
		return Entries;
	}

	/** Reads the Struct payload of the object at ObjectPath; false if absent or corrupt. OutUnresolvedObjectPaths gets references left null. */
	COREUOBJECT_API bool Read(const FSoftObjectPath& ObjectPath, const UScriptStruct* Struct, FInstancedStruct& OutStruct,
		TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr) const;
	/** Reads into OutMemory, an instance of Struct; properties the payload lacks keep their values. */
	COREUOBJECT_API bool Read(const FSoftObjectPath& ObjectPath, const UScriptStruct* Struct, void* OutMemory,
		TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr) const;

	template <typename T>
	bool Read(const FSoftObjectPath& ObjectPath, T& OutValue, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr) const
	{
		return Read(ObjectPath, TBaseStructure<T>::Get(), &OutValue, OutUnresolvedObjectPaths);
	}

	/**
	 * Reads the payload of GetEntries()[EntryIndex] into OutMemory, an instance of its Struct. False if the reader is not open, the
	 * index is out of range, OutMemory is null, the struct is unknown or the payload is corrupt.
	 */
	COREUOBJECT_API bool ReadEntry(int32 EntryIndex, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr) const;

private:
	int32 FindEntryIndex(const FSoftObjectPath& ObjectPath, const UScriptStruct* Struct) const;
	bool ReadEntryInto(int32 EntryIndex, void* OutMemory, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths) const;

	FArchive* Archive = nullptr;
	TUniquePtr<FIndex> Index;
	TArray<FEntryInfo> Entries;
	/** Entry indices by object path, built by the first read by path. */
	mutable TMultiMap<FSoftObjectPath, int32> EntriesByObjectPath;
	/** The linker's name map as FNames. */
	TArray<FName> LinkerNames;
};

} // namespace UE::PackageStructuredMetadata

/**
 * What the save in progress writes, for UObject::GetPackageStructuredMetadata hooks. Valid only during the hook call and on its thread:
 * do not keep it. Ask only about objects the package references.
 */
struct FPackageStructuredMetadataSaveQueries
{
	/**
	 * Whether the save writes the object: for an object of the package being saved, whether it is exported; for an object of another
	 * package, whether it passes SavePackage's saveable test (this does not say whether that package's own save writes it).
	 */
	TFunction<bool(const UObject*)> IsSaved;
};

/**
 * Passed to UObject::GetPackageStructuredMetadata. A struct is left out if it hard-references an object the package does not save
 * or uses a custom version the exports do not; lazy object pointers are not supported. Keep structs small: every editor load reads them.
 * Valid during the hook call only: a hook must not keep the context (see FPackageStructuredMetadataSaveQueries).
 */
class FPackageStructuredMetadataContext
{
public:
	/**
	 * InSaveQueries: the save in progress (SavePackage), or the queries a test builds to simulate one. Its IsSaved function must be set
	 * (ensured); left unset, it answers false. The queries must outlive the context.
	 */
	COREUOBJECT_API FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InOutBuilder, const FPackageStructuredMetadataSaveQueries& InSaveQueries);

	/** The queries must outlive the context: a temporary would not. */
	FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InOutBuilder, const FPackageStructuredMetadataSaveQueries&& InSaveQueries) = delete;

	/**
	 * Without save queries, for the callers that call the hooks outside a save: there is no save to ask, so IsSaved ensures and answers
	 * false. A hook that asks it must be called by a save, or with the queries a test builds to simulate one.
	 */
	COREUOBJECT_API FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InBuilder);

	/** The object whose hook is called: in a save, the export being saved. */
	const UObject* GetObject() const
	{
		return Object;
	}

	/** The package of the object: in a save, the package being saved. */
	const UPackage* GetPackage() const
	{
		return Package;
	}

	/** Whether the save in progress writes InObject (see FPackageStructuredMetadataSaveQueries::IsSaved). False for null. */
	COREUOBJECT_API bool IsSaved(const UObject* InObject) const;

	/** Adds a copy of a native struct without a native Serialize, once per struct type. False if rejected. */
	COREUOBJECT_API bool Add(FConstStructView Struct);
	COREUOBJECT_API bool Add(const UScriptStruct* Struct, const void* Memory);

	template <typename T>
	bool Add(const T& Value)
	{
		static_assert(!TStructOpsTypeTraits<T>::WithSerializer && !TStructOpsTypeTraits<T>::WithStructuredSerializer,
			"Package structured metadata payloads use tagged property serialization; the struct must not have a native Serialize");
		return Add(FConstStructView::Make(Value));
	}

private:
	const UObject* Object = nullptr;
	const UPackage* Package = nullptr;
	UE::PackageStructuredMetadata::FBuilder& Builder;
	const FPackageStructuredMetadataSaveQueries& SaveQueries;
};
