// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"

class FDirectoryWatcherModule;
class FName;
class FString;
class IDirectoryWatcher;

namespace UE::FileSandboxCore
{
/** Utility for applying changes from manifest file to the current IPlatformFile. */
void ReplayChanges(TConstArrayView<FString> DeletedFiles, TConstArrayView<FString> ModifiedFiles, TConstArrayView<FString> AddedFiles);
	
/** Refreshes the assets registry after making underlying file changes. */
void SynchronizeAssetRegistry();

/** Finishes loading the package, if currently async loading, and detaches the linker. */
void FlushPackageLoading(const FString& InPackageName, bool bForceBulkDataLoad = true);
/** Alternate variant that flushes package loading by filename instead. */
bool FlushPackageFile(const FString& InFilename, FName* OutPackageName = nullptr, bool bForceLoad = true);
	
#if UE_SANDBOX_WITH_DIRECTORY_WATCHER
FDirectoryWatcherModule& GetDirectoryWatcherModule();
FDirectoryWatcherModule* GetDirectoryWatcherModuleIfLoaded();
IDirectoryWatcher* GetDirectoryWatcher();
IDirectoryWatcher* GetDirectoryWatcherIfLoaded();
#endif
}
