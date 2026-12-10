// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ResourceSource.h"

#include "Async/AsyncFileHandle.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

#include "TextureSynthesisCoreLog.h"

namespace UE::TextureSynthesis
{
namespace ResourceSourcePrivate
{
/**
 * The lock of the default source's state: the resolver, the override folder and the logged choice. Constant-initialized,
 * so it outlives every task at exit. Never re-entered: the resolver and the folder checks run without it.
 */
UE::FMutex DefaultSourceLock;

#if !UE_BUILD_SHIPPING
/**
 * The value of TextureSynthesis.ModelSource, copied on the game thread whenever it is set, under ModelSourceValueLock:
 * the console variable's own string is written by the game thread without a lock, and the override is read on any thread.
 */
UE::FMutex ModelSourceValueLock;

FString& ModelSourceValue()
{
	static FString Value;
	return Value;
}

void OnModelSourceChanged(IConsoleVariable* Variable)
{
	const FString Value = Variable->GetString();
	UE::TUniqueLock Lock(ModelSourceValueLock);
	ModelSourceValue() = Value;
}

TAutoConsoleVariable<FString> CVarModelSource(
	TEXT("TextureSynthesis.ModelSource"),
	FString(),
	TEXT("Settings override of the texture synthesis model: a Resources folder with loose model files, for development. Empty uses the\n")
	TEXT("default TS config asset of the texture synthesis settings (UTextureSynthesisSettings::DefaultConfig). The command line\n")
	TEXT("-TextureSynthesisModel=<folder> takes precedence. Read each time the default model source is needed."),
	FConsoleVariableDelegate::CreateStatic(&OnModelSourceChanged),
	ECVF_Default);
#endif

FDefaultResourceSourceResolver& DefaultResolver()
{
	static FDefaultResourceSourceResolver Resolver;
	return Resolver;
}

/** A read of FFolderResourceSource::StartRead: an asynchronous file handle and its one read request. */
class FFolderReadRequest final : public IResourceReadRequest
{
public:
	explicit FFolderReadRequest(TUniquePtr<IAsyncReadFileHandle> InHandle)
		: Handle(MoveTemp(InHandle))
	{
	}

	virtual ~FFolderReadRequest() override
	{
		// A request is waited for before it is deleted, and deleted before its handle (IAsyncReadFileHandle).
		if (Request.IsValid())
		{
			Request->WaitCompletion();
			Request.Reset();
		}
		Handle.Reset();
	}

	TUniquePtr<IAsyncReadFileHandle> Handle;
	TUniquePtr<IAsyncReadRequest> Request;
	/** Valid until the request has called it, as ReadRequest requires. */
	FAsyncFileCallBack Callback;
};

class FFolderResourceSource final : public IResourceSource
{
public:
	explicit FFolderResourceSource(const FString& InDirectory)
		: Directory(FPaths::ConvertRelativePathToFull(InDirectory))
	{
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		const FString Path = GetLocalFilePath(RelativePath);
		if (IFileManager::Get().FileExists(*Path))
		{
			return true;
		}
		// A folder exists for a reader only when it holds a file, as in a config asset, whose table has no empty folders.
		bool bHoldsFile = false;
		IFileManager::Get().IterateDirectoryRecursively(*Path, [&bHoldsFile](const TCHAR*, bool bIsDirectory)
		{
			bHoldsFile = !bIsDirectory;
			return !bHoldsFile;
		});
		return bHoldsFile;
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		const FString Path = GetLocalFilePath(RelativePath);
		if (!FFileHelper::LoadFileToArray(OutBytes, *Path, FILEREAD_Silent))
		{
			// Freed, not reset: on Linux a folder opens and LoadFileToArray allocates its size before failing, and a failed
			// read must hold no bytes whichever way it was read (StartRead).
			OutBytes.Empty();
			OutError = FString::Printf(TEXT("Cannot read %s"), *Path);
			return false;
		}
		return true;
	}

	/** Reads on the I/O threads into OutBytes, sized from the file size first; the messages are those of Read. */
	virtual TUniquePtr<IResourceReadRequest> StartRead(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError, FResourceReadCompleted OnCompleted) const override
	{
		const FString Path = GetLocalFilePath(RelativePath);
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const int64 Size = PlatformFile.FileSize(*Path);
		// A missing file or a folder has no size; the size limit is LoadFileToArray's.
		TUniquePtr<IAsyncReadFileHandle> Handle(Size > 0 && Size + 2 <= MAX_int32 ? PlatformFile.OpenAsyncRead(*Path) : nullptr);
		if (!Handle.IsValid())
		{
			// An empty file reads synchronously: an asynchronous read takes at least one byte.
			const bool bRead = Size == 0 && Read(RelativePath, OutBytes, OutError);
			if (!bRead)
			{
				OutBytes.Empty();
				OutError = FString::Printf(TEXT("Cannot read %s"), *Path);
			}
			OnCompleted(bRead);
			return nullptr;
		}

		// Allocated as LoadFileToArray allocates (two bytes of slack), so that a model reports the same allocated size
		// whichever way its files were read.
		OutBytes.Reset(static_cast<int32>(Size) + 2);
		OutBytes.AddUninitialized(static_cast<int32>(Size));
		TUniquePtr<FFolderReadRequest> Request = MakeUnique<FFolderReadRequest>(MoveTemp(Handle));
		Request->Callback = [&OutBytes, &OutError, Path, Size, OnCompleted = MoveTemp(OnCompleted)](bool bWasCancelled, IAsyncReadRequest* ReadRequest)
		{
			// A file that no longer opens completes as a cancelled read. The generic handle does not report a short read, so
			// a file that changed its size meanwhile fails, as LoadFileToArray fails on it.
			const bool bRead = !bWasCancelled && ReadRequest && ReadRequest->GetReadResults() != nullptr
				&& FPlatformFileManager::Get().GetPlatformFile().FileSize(*Path) == Size;
			if (!bRead)
			{
				OutBytes.Empty();
				OutError = FString::Printf(TEXT("Cannot read %s"), *Path);
			}
			OnCompleted(bRead);
		};
		Request->Request.Reset(Request->Handle->ReadRequest(0, Size, AIOP_Normal, &Request->Callback, OutBytes.GetData()));
		if (!Request->Request.IsValid())
		{
			Request->Callback(/*bWasCancelled*/ true, nullptr);
		}
		return Request;
	}

	virtual FString GetDescription() const override
	{
		return FString::Printf(TEXT("folder %s"), *Directory);
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return GetLocalFilePath(RelativePath);
	}

	virtual FString GetLocalFilePath(const FString& RelativePath) const override
	{
		return RelativePath.IsEmpty() ? Directory : Directory / RelativePath;
	}

	virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const override
	{
		OutPaths.Reset();
		if (!IFileManager::Get().DirectoryExists(*Directory))
		{
			OutError = FString::Printf(TEXT("%s is not a folder."), *Directory);
			return false;
		}
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), /*Files*/ true, /*Directories*/ false);
		OutPaths.Reserve(Files.Num());
		for (FString& File : Files)
		{
			FPaths::NormalizeFilename(File);
			FPaths::MakePathRelativeTo(File, *(Directory / TEXT("")));
			OutPaths.Add(MoveTemp(File));
		}
		OutPaths.Sort();
		return true;
	}

private:
	FString Directory;
};
}

TUniquePtr<IResourceReadRequest> IResourceSource::StartRead(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError, FResourceReadCompleted OnCompleted) const
{
	const bool bRead = Read(RelativePath, OutBytes, OutError);
	OnCompleted(bRead);
	return nullptr;
}

TSharedRef<const IResourceSource> MakeFolderResourceSource(const FString& Directory)
{
	return MakeShared<ResourceSourcePrivate::FFolderResourceSource>(Directory);
}

bool ReadResourceText(const IResourceSource& Source, const FString& RelativePath, FString& OutText, FString& OutError)
{
	TArray<uint8> Bytes;
	if (!Source.Read(RelativePath, Bytes, OutError))
	{
		return false;
	}
	FFileHelper::BufferToString(OutText, Bytes.GetData(), Bytes.Num());
	return true;
}

FString CombineResourcePath(const FString& Directory, const FString& Name)
{
	return Directory.IsEmpty() ? Name : Directory + TEXT("/") + Name;
}

FString GetResourceDirectory(const FString& RelativePath)
{
	int32 Slash = INDEX_NONE;
	return RelativePath.FindLastChar(TEXT('/'), Slash) ? RelativePath.Left(Slash) : FString();
}

FString GetPluginResourcesDirectory()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("TextureSynthesis"));
	return Plugin.IsValid() ? FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Resources")) : FString();
}

FString GetModelSourceOverride()
{
#if UE_BUILD_SHIPPING
	return FString();
#else
	// The command line wins over the console variable (an ini [ConsoleVariables] entry or a console command). A path
	// stops at white space only, so that a folder with a comma or a parenthesis is taken whole; quote a path with spaces.
	FString Override;
	if (FParse::Value(FCommandLine::Get(), TEXT("TextureSynthesisModel="), Override, /*bShouldStopOnSeparator*/ false) && !Override.IsEmpty())
	{
		return Override;
	}
	// The game thread, which writes the variable, reads it directly and refreshes the copy, so that the copy is current
	// also when the variable got its value before its change callback was bound (an ini value set before registration).
	if (IsInGameThread())
	{
		const FString Value = ResourceSourcePrivate::CVarModelSource.GetValueOnGameThread();
		UE::TUniqueLock Lock(ResourceSourcePrivate::ModelSourceValueLock);
		ResourceSourcePrivate::ModelSourceValue() = Value;
		return Value;
	}
	UE::TUniqueLock Lock(ResourceSourcePrivate::ModelSourceValueLock);
	return ResourceSourcePrivate::ModelSourceValue();
#endif
}

void SetDefaultResourceSourceResolver(FDefaultResourceSourceResolver Resolver)
{
	UE::TUniqueLock Lock(ResourceSourcePrivate::DefaultSourceLock);
	ResourceSourcePrivate::DefaultResolver() = MoveTemp(Resolver);
}

TSharedPtr<const IResourceSource> GetDefaultResourceSource(FString& OutError)
{
	using namespace ResourceSourcePrivate;
	// The folder of an override is made again only when the override changes; the resolver keeps its own source and
	// replaces it when its asset is imported again. The choice is logged when it changes. Objects that the process
	// shares (the default FNv1 sampling map, the lip coverage, the default curvature kernels) keep the data of the
	// source they were built from.
	static TSharedPtr<const IResourceSource> OverrideSource;
	static FString OverridePath;
	// Weak, so that a new source at the address of a freed one is a new choice.
	static TWeakPtr<const IResourceSource> Logged;

	// Load order: the settings override (a loose Resources folder), then the default TS config asset, then nothing. A
	// source that is named but does not open is an error, not a fallback: a broken asset is never replaced by other data
	// without notice.
	TSharedPtr<const IResourceSource> Resolved;
	const TCHAR* Origin = nullptr;
	FString Error;
	const FString Override = GetModelSourceOverride();
	if (!Override.IsEmpty())
	{
		Origin = TEXT("settings override TextureSynthesis.ModelSource / -TextureSynthesisModel");
		{
			UE::TUniqueLock Lock(DefaultSourceLock);
			if (OverrideSource.IsValid() && Override == OverridePath)
			{
				Resolved = OverrideSource;
			}
		}
		// The folder is checked without the lock; two threads that see a new override may both make a source, and the
		// first one stored is kept.
		if (!Resolved.IsValid() && IFileManager::Get().DirectoryExists(*Override))
		{
			const TSharedRef<const IResourceSource> Made = MakeFolderResourceSource(Override);
			UE::TUniqueLock Lock(DefaultSourceLock);
			if (!OverrideSource.IsValid() || Override != OverridePath)
			{
				OverrideSource = Made;
				OverridePath = Override;
			}
			Resolved = OverrideSource;
		}
		else if (!Resolved.IsValid())
		{
			Error = FString::Printf(TEXT("%s is not a folder. The override must name a Resources folder with loose model files."),
				*FPaths::ConvertRelativePathToFull(Override));
		}
	}
	else
	{
		// The resolver may load the config asset on the game thread, so it runs without the lock: a thread that waits for
		// the lock never waits for that load.
		FDefaultResourceSourceResolver Resolver;
		{
			UE::TUniqueLock Lock(DefaultSourceLock);
			Resolver = DefaultResolver();
		}
		if (Resolver)
		{
			Origin = TEXT("default TS config asset of the texture synthesis settings");
			Resolved = Resolver(Error);
		}
		else
		{
			Error = TEXT("No texture synthesis model: no settings override is set, and the module TextureSynthesis, which resolves the default TS config asset, is not loaded.");
		}
	}

	// Only the choice is taken under the lock; the log runs without it.
	bool bNewChoice = false;
	{
		UE::TUniqueLock Lock(DefaultSourceLock);
		if (!Resolved.IsValid())
		{
			Logged.Reset();
		}
		else if (Logged.Pin() != Resolved)
		{
			Logged = Resolved;
			bNewChoice = true;
		}
	}
	if (!Resolved.IsValid())
	{
		OutError = Origin ? FString::Printf(TEXT("Texture synthesis model (%s): %s"), Origin, *Error) : Error;
		// A warning: the callers own the severity of the failure and report it again with their context.
		UE_LOGF(LogTextureSynthesisCore, Warning, "%ls", *OutError);
		return nullptr;
	}
	if (bNewChoice)
	{
		// A config asset names its model version and entries in its description; for a folder the model load logs them.
		UE_LOGF(LogTextureSynthesisCore, Display, "Texture synthesis model source: %ls (%ls)", *Resolved->GetDescription(), Origin);
	}
	return Resolved;
}
}
