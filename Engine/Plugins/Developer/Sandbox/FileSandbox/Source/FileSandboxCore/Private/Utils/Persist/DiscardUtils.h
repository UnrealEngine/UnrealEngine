// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Sandbox/Platform/SandboxedPlatformFilePath.h"
#include "Templates/Function.h"

class IPlatformFile;

namespace UE::FileSandboxCore
{
struct FFileChange;
struct FSandboxMountPoint;
	
void DiscardRemovedPaths(
	const TSet<FSandboxPath>& InDeletedSandboxPaths, IPlatformFile& InLowerLevel, 
	TArray<FName>& OutPackagesPendingPurge,
	TFunctionRef<void(const FFileChange&)> InProcessFileChangeCallback = [](const FFileChange&){}
	);
	
void DiscardAddedAndModifiedPaths(
	TConstArrayView<FSandboxMountPoint> InMountPoints, IPlatformFile& InLowerLevel, 
	TArray<FName>& OutPackagesPendingHotReload,
	TArray<FName>& OutPackagesPendingPurge,
	TFunctionRef<void(const FFileChange&)> InProcessFileChangeCallback = [](const FFileChange&){}
	);
}
