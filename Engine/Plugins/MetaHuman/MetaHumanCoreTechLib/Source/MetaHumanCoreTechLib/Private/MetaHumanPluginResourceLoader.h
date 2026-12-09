// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "resourceloader/IMetaHumanFileResourceLoader.h"

class IMetaHumanResourceArchive;
struct JsonElement;

class FMetaHumanPluginResourceLoader : public coretechlib::epic::nls::IMetaHumanFileResourceLoader
{
public:
	// IMetaHumanFileResourceLoader

	virtual ~FMetaHumanPluginResourceLoader() override = default;
	
	virtual bool Exists(const char* InPathUtf8) const override;
	virtual bool ReadAllText(const char* InPathUtf8, char*& OutData, std::size_t& OutSize) const override;
	virtual bool ReadAllBytes(const char* InPathUtf8, void*& OutData, std::size_t& OutSize) const override;
	virtual void Free(const void* InPtr) const override;
	virtual bool ResolveDataLoadingPath(const char* InBasePathUtf8, const std::size_t& InBaseSize,
		const char* InAppendPathUtf8, std::size_t& InAppendSize, char*& OutPathUtf8, std::size_t& OutSize) const override;

	/** Serves files under InMountDir from InArchive instead of the file system. The most recent mount wins on overlap. */
	bool MountArchive(const FString& InMountDir, TSharedRef<IMetaHumanResourceArchive> InArchive);

	/** Removes a mount previously added with the same directory and archive. Returns false if there was none. */
	bool UnmountArchive(const FString& InMountDir, const TSharedRef<IMetaHumanResourceArchive>& InArchive);

private:
	struct FArchiveMount
	{
		FString MountDir;
		TSharedRef<IMetaHumanResourceArchive> Archive;
	};

	/** Finds the archive mounted over InPathUtf8 and the path relative to its mount; null if the path is under no mount. */
	TSharedPtr<IMetaHumanResourceArchive> FindArchiveForPath(const char* InPathUtf8, FString& OutRelativePath) const;

	/** Returns the newest mount whose directory contains InNormalizedPath, or null. MountsLock must be held. */
	const FArchiveMount* FindMountForNormalizedPath(const FString& InNormalizedPath) const;

	mutable FRWLock MountsLock;
	TArray<FArchiveMount> Mounts;
};
