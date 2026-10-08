// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"

class FArchive;
class FLinkerLoad;
class UObject;
class UPackage;
class UScriptStruct;

/**
 * Editor-only package structured metadata: plain UStruct instances contributed by exports through UObject::GetPackageStructuredMetadata.
 * The section is written into the package header by SavePackage and can be read back from the package file without a linker and
 * without loading any object, through FReader.
 *
 * Payload structs must be native C++ structs without a native Serialize (their members may have one, e.g. FSoftObjectPath), and an
 * export may add each struct type once; Add rejects anything else with an ensure. A payload may only use custom versions the package's
 * exports already use; SavePackage leaves out, with an ensure, a payload that needs any other. Object references in a payload may only point at objects the
 * package already saves as imports or exports. Soft and weak references (TWeakObjectPtr means "resolve if loaded") need no such
 * entry; they go through the package's soft object path table.
 * The on-disk format is internal (UObject/PackageStructuredMetadataFormat.h).
 */
namespace UE::PackageStructuredMetadata
{

class FBuilder;
struct FIndex;
struct FPackageSource;

/**
 * Controls how object references inside a payload are resolved. By default a reference whose object is not already in memory reads
 * back as null, so reading a payload never loads anything.
 */
struct FReadPayloadOptions
{
	/** Load referenced objects that are not in memory instead of leaving the reference null. */
	bool bLoadReferencedObjects = false;

	/** When set, receives the path of every object reference left null because its object was not in memory or failed to load. */
	TArray<FString>* OutUnresolvedObjectPaths = nullptr;
};

/**
 * Reads the structured metadata of a package by object path and struct type. Open it from an FLinkerLoad, or from an FPackageReader
 * with UE::PackageStructuredMetadata::OpenReader (AssetRegistry/PackageStructuredMetadataReader.h).
 */
class FReader
{
public:
	struct FEntryInfo
	{
		/** Path of the contributing export relative to its package, as UObject::GetPathName(Package) writes it, e.g. "MyAsset:SubObject". */
		FString ObjectPath;
		/** Path of the payload's struct, e.g. "/Script/Engine.Transform". */
		FString StructPath;
		/** The payload's struct, after redirects; null if it no longer exists. */
		const UScriptStruct* Struct = nullptr;
	};

	COREUOBJECT_API explicit FReader(const FReadPayloadOptions& InOptions = FReadPayloadOptions());
	COREUOBJECT_API ~FReader();
	UE_NONCOPYABLE(FReader);

	/**
	 * Reads the structured metadata of the package Linker loads, through the linker's loader and tables; nothing is loaded. The linker
	 * must outlive this reader and not be loading while it reads. False if the data is corrupt; true with no entries when there is none.
	 */
	COREUOBJECT_API bool Open(FLinkerLoad& Linker);

	/** Same, from the parts of an opened package. FPackageSource is internal (UObject/PackageStructuredMetadataFormat.h). */
	COREUOBJECT_API bool Open(const FPackageSource& Source);

	/** The entries, grouped by object in export order. */
	TConstArrayView<FEntryInfo> GetEntries() const
	{
		return Entries;
	}

	/**
	 * Reads the payload Struct added for ObjectPath (see FEntryInfo) into a new instance of Struct, resolving object references per the
	 * options given at construction. False if there is none or the data is corrupt. GetEntries lists what can be read.
	 */
	COREUOBJECT_API bool Read(FStringView ObjectPath, const UScriptStruct* Struct, FInstancedStruct& OutStruct) const;
	/** Same, into existing memory of exactly Struct. */
	COREUOBJECT_API bool Read(FStringView ObjectPath, const UScriptStruct* Struct, void* OutMemory) const;

	template <typename T>
	bool Read(FStringView ObjectPath, T& OutValue) const
	{
		return Read(ObjectPath, TBaseStructure<T>::Get(), &OutValue);
	}

private:
	FReadPayloadOptions Options;
	FArchive* Archive = nullptr;
	TUniquePtr<FIndex> Index;
	TArray<FEntryInfo> Entries;
	/** The name map as FNames when opened from a linker, whose name map holds FNameEntryIds. */
	TArray<FName> LinkerNames;
};

} // namespace UE::PackageStructuredMetadata

/**
 * Passed to UObject::GetPackageStructuredMetadata. Structs added here are copied into the package structured metadata, keyed by the object being saved.
 */
class FPackageStructuredMetadataContext
{
public:
	COREUOBJECT_API FPackageStructuredMetadataContext(const UObject* InObject, const UPackage* InPackage, UE::PackageStructuredMetadata::FBuilder& InBuilder);

	/** The export being queried. */
	const UObject* GetObject() const
	{
		return Object;
	}

	/** The package being saved. */
	const UPackage* GetPackage() const
	{
		return Package;
	}

	/**
	 * Adds a struct instance for GetObject(), once per struct type. The struct must be native, without a native Serialize: the typed
	 * overload rejects a native Serialize at compile time. Returns false, with an ensure, for a struct that breaks these rules, and
	 * without one for a null struct or memory; nothing is added then.
	 */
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
};
