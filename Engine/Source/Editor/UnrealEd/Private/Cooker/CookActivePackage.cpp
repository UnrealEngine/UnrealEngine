// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/CookActivePackage.h"

// Thread_local active cook package name for crash context diagnostics.
// Propagated to child tasks via FInheritedContextExtension.
static thread_local FName GCookActivePackageName;

static UE::FInheritedContextExtension& GetCookActivePackageExtension()
{
	static UE::FInheritedContextExtension Extension = UE::MakeInheritedContextExtension(
		[]() -> FName& { return GCookActivePackageName; });
	return Extension;
}

FName UE::Cook::GetCookActivePackageName()
{
	return GCookActivePackageName;
}

UE::Cook::FScopedCookActivePackage::FScopedCookActivePackage(FName PackageName, FName PackageTrackingOpsName)
	: PreviousPackageName(GCookActivePackageName)
	, ExtensionScope(GetCookActivePackageExtension())
{
	GCookActivePackageName = PackageName;
	if (!PackageTrackingOpsName.IsNone())
	{
		UE_TRACK_REFERENCING_PACKAGE_ACTIVATE_SCOPE_VARIABLE(TrackingScope, PackageName, PackageTrackingOpsName);
	}
}

UE::Cook::FScopedCookActivePackage::~FScopedCookActivePackage()
{
	GCookActivePackageName = PreviousPackageName;
}
