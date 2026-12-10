// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis
{
/**
 * A read started by IResourceSource::StartRead. Destroying it waits until the read has finished and its completion
 * function has returned, then releases what the read holds (the I/O request, then the file handle). It is destroyed by
 * the thread that started it, never in the completion function.
 */
class IResourceReadRequest
{
public:
	virtual ~IResourceReadRequest() = default;
};

/** Called once when a read of IResourceSource::StartRead has finished: true with the bytes, false with the reason. */
using FResourceReadCompleted = TFunction<void(bool bRead)>;

/**
 * Where the files of the texture synthesis model come from. Every reader of a model file goes through a source and
 * names the file by its path relative to the plugin's Resources folder, with forward slashes, for example
 * "Config/texture_synthesis.json" or "LinearModel/HT_F_512/ts_params.json".
 *
 * A source does not change after it is made, and every function may be called from any thread.
 */
class IResourceSource
{
public:
	virtual ~IResourceSource() = default;

	/** True when RelativePath names a file, or a folder that holds at least one file. */
	virtual bool Exists(const FString& RelativePath) const = 0;

	/** Reads the whole file. On failure OutBytes is empty and OutError names the file and the reason. */
	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const = 0;

	/**
	 * Starts reading the whole file into OutBytes, with the result that Read gives, and returns without waiting where the
	 * source can (the folder source reads on the I/O threads). OnCompleted runs exactly once, on any thread, when OutBytes
	 * holds the bytes or is empty with OutError set; it may run before StartRead returns. It must not block and must not
	 * destroy the request. OutBytes and OutError belong to the read until then; the caller keeps them alive and destroys
	 * the returned request (null when nothing is outstanding) after OnCompleted, or to wait for the read.
	 * The default calls Read on the calling thread and then OnCompleted.
	 */
	UE_API virtual TUniquePtr<IResourceReadRequest> StartRead(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError, FResourceReadCompleted OnCompleted) const;

	/** The source for logs, for example "folder /Engine/Plugins/.../Resources" or "config asset /TextureSynthesis/... (...)". */
	virtual FString GetDescription() const = 0;

	/** A file of the source for messages: its absolute path in a folder, "<asset path>:<relative path>" in a config asset. */
	virtual FString DescribeFile(const FString& RelativePath) const = 0;

	/**
	 * The file on disk that holds RelativePath, or an empty string when the source has no loose files (a config asset).
	 * Only the config hot reload uses it, for the modification time; readers never open it.
	 */
	virtual FString GetLocalFilePath(const FString& RelativePath) const
	{
		return FString();
	}

	/**
	 * Every file of the source as a relative path, sorted. False with OutError when the source cannot list its files,
	 * which is the default; the folder source and the config asset's sources list them.
	 */
	virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const
	{
		OutPaths.Reset();
		OutError = FString::Printf(TEXT("The model source %s cannot list its files."), *GetDescription());
		return false;
	}

	/**
	 * False once the files behind the source were replaced, for example when its config asset was imported again. The
	 * process then stops sharing models loaded from it, so that the next load reads the new files; models that are
	 * loaded keep what they read.
	 */
	virtual bool IsCurrent() const
	{
		return true;
	}
};

/**
 * Resolves the model source that the process uses when no settings override is set. The module that holds the config
 * asset (TextureSynthesis) registers it: the core module knows no UObject. Called from any thread without the lock of
 * GetDefaultResourceSource; on the game thread it may load the asset, elsewhere it returns the asset already resolved
 * or an error. It keeps its own lock. Returns null with a reason when no model is found.
 */
using FDefaultResourceSourceResolver = TFunction<TSharedPtr<const IResourceSource>(FString& OutError)>;

/** A source that reads the loose files of a folder, for example the plugin's Resources folder. */
UE_API TSharedRef<const IResourceSource> MakeFolderResourceSource(const FString& Directory);

/** Reads a file of the source as text, with the conversion of FFileHelper::LoadFileToString (byte order mark, UTF-8). */
UE_API bool ReadResourceText(const IResourceSource& Source, const FString& RelativePath, FString& OutText, FString& OutError);

/** Joins two relative paths with a forward slash. An empty Directory returns Name. */
UE_API FString CombineResourcePath(const FString& Directory, const FString& Name);

/** The folder part of a relative path: "A/B" for "A/B/c.json", empty for "c.json". */
UE_API FString GetResourceDirectory(const FString& RelativePath);

/**
 * The plugin's loose Resources folder, absolute, or an empty string when the plugin TextureSynthesis is not found. It is
 * the import source of the config asset and the tests' reference; the process reads it only through the override.
 */
UE_API FString GetPluginResourcesDirectory();

/**
 * The settings override: the command line -TextureSynthesisModel=<folder>, else the console variable TextureSynthesis.ModelSource. Empty when not
 * set. Development only: Shipping builds have neither and always return an empty string.
 */
UE_API FString GetModelSourceOverride();

/** Registers the resolver of the default model source (see FDefaultResourceSourceResolver). An empty function removes it. */
UE_API void SetDefaultResourceSourceResolver(FDefaultResourceSourceResolver Resolver);

/**
 * The model source of the process: the source of the bundled config, the lip mask, the default curvature kernels and
 * the default FNv1 sampling map. The load order is:
 *   1. the settings override, a Resources folder for development: the command line -TextureSynthesisModel=<folder>,
 *      else the console variable TextureSynthesis.ModelSource (also settable in an ini's [ConsoleVariables]); not in Shipping;
 *   2. the registered resolver: the default TS config asset of the texture synthesis settings (TextureSynthesisSettings.h);
 *   3. nothing: an error. There is no silent fallback to the loose folder.
 * A source that is chosen but does not open is an error; the next one is not tried. The choice is logged each time it
 * changes. Null with a reason when no model is found; the reason is also logged as a warning.
 */
UE_API TSharedPtr<const IResourceSource> GetDefaultResourceSource(FString& OutError);
}

#undef UE_API
