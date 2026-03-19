// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/InheritedContext.h"
#include "Misc/PackageAccessTracking.h"
#include "UObject/NameTypes.h"

namespace UE::Cook
{

/** Get the active cook package name for the current thread. Thread-safe (thread_local). */
FName GetCookActivePackageName();

/**
 * RAII scope that sets the active cook package for crash-context diagnostics and package access tracking.
 * Thread-safe and task-friendly:
 * - Crash context uses a thread_local FName propagated to child tasks via FInheritedContextExtension.
 * - Package access tracking uses FPackageAccessRefScope which is already thread_local and InheritedContext-aware.
 */
struct FScopedCookActivePackage
{
	FScopedCookActivePackage(FName PackageName, FName PackageTrackingOpsName);
	~FScopedCookActivePackage();

	UE_NONCOPYABLE(FScopedCookActivePackage);

private:
	FName PreviousPackageName;
	UE::FInheritedContextExtensionScope ExtensionScope;
	UE_TRACK_REFERENCING_PACKAGE_DECLARE_SCOPE_VARIABLE(TrackingScope);
};

} // namespace UE::Cook
