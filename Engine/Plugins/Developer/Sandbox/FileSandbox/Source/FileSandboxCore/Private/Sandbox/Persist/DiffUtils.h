// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Sandbox/Platform/SandboxedPlatformFilePath.h"
#include "Templates/FunctionFwd.h"

namespace UE::FileSandboxCore
{
struct FSandboxMountPoint;

using FHandleFilePathSignature = void(const FSandboxedPlatformFilePath& InPath);

/** 
 * Analyzes the file action the sandbox system would perform on files previously marked for remove.
 * This compares whether the non-sandbox path still exists, i.e. whether the file was already removed (externally).
 * 
 * This is useful if you're the state from the manifest file and need to compare against the current disk state.
 * 
 * @param InPlatformFile The lower level platform file, i.e. the one that FSandboxPlatformFile wraps.
 * @param InFilesMarkedForRemove The files to analyze.
 * @param InHandleRemovedFile Invoked for each file that still should be marked as removed.
 */
void AnalyzeFilesMarkedRemoved(
	IPlatformFile& InPlatformFile,
	const TSet<FNonSandboxPath>& InFilesMarkedForRemove, 
	TFunctionRef<void(const FNonSandboxPath&)> InHandleRemovedFile
	);

/** 
 * Recursively iterates the files in the mount points and determines whether the present files would be
 * - editing the non-sandbox counterpart, or
 * - adding a new file to the non-sandbox.
 * This is useful if you're the state from the manifest file and need to compare against the current disk state.
 * 
 * @param InPlatformFile The lower level platform file, i.e. the one that FSandboxPlatformFile wraps.
 * @param InSandboxMountPoints The sandbox mountpoints
 * @param InHandleEditedFile Invoked for each file that should be marked as edited.
 * @param InHandleAddedFile Invoked for each file that should be marked as added.
 */
void ScanForEditedOrAddedFiles(
	IPlatformFile& InPlatformFile,
	TConstArrayView<FSandboxMountPoint> InSandboxMountPoints,
	TFunctionRef<FHandleFilePathSignature> InHandleEditedFile,
	TFunctionRef<FHandleFilePathSignature> InHandleAddedFile
	);
}