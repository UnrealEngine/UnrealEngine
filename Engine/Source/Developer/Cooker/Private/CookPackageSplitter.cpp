// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CookPackageSplitter.h"

#if WITH_EDITOR
#include "Cooker/CookDependency.h"
#include "Cooker/CookLog.h"
#include "Cooker/CookPopulateContextData.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"

const TCHAR* ICookPackageSplitter::GetGeneratedPackageSubPath()
{
	return FPackageName::GetGeneratedPackageSubPath();
}

bool ICookPackageSplitter::IsUnderGeneratedPackageSubPath(FStringView FileOrLongPackagePath)
{
	return FPackageName::IsUnderGeneratedPackageSubPath(FileOrLongPackagePath);
}

FString ICookPackageSplitter::ConstructGeneratedPackageName(FName OwnerPackageName, FStringView RelPath,
	FStringView GeneratedRootOverride)
{
	FString PackageRoot;
	if (GeneratedRootOverride.IsEmpty())
	{
		PackageRoot = OwnerPackageName.ToString();
	}
	else
	{
		PackageRoot = GeneratedRootOverride;
	}
	return FPaths::RemoveDuplicateSlashes(FString::Printf(TEXT("/%s/%s/%.*s"),
		*PackageRoot, GetGeneratedPackageSubPath(), RelPath.Len(), RelPath.GetData()));
}

ICookPackageSplitter::FPopulateContext::FPopulateContext(UE::Cook::CookPackageSplitter::FPopulateContextData& InData)
	: Data(InData)
{
}

UPackage* ICookPackageSplitter::FPopulateContext::GetOwnerPackage() const
{
	return Data.OwnerPackage;
}

UObject* ICookPackageSplitter::FPopulateContext::GetOwnerObject() const
{
	return Data.OwnerObject;
}

TConstArrayView<ICookPackageSplitter::FGeneratedPackageForPopulate>& ICookPackageSplitter::FPopulateContext::GetGeneratedPackages()
{
	return Data.GeneratedPackages;
}

bool ICookPackageSplitter::FPopulateContext::IsCalledOnGenerator() const
{
	return Data.TargetGeneratedPackage == nullptr;
}

UPackage* ICookPackageSplitter::FPopulateContext::GetTargetPackage() const
{
	return Data.TargetGeneratedPackage ? Data.TargetGeneratedPackage->Package : Data.OwnerPackage;
}

const ICookPackageSplitter::FGeneratedPackageForPopulate* ICookPackageSplitter::FPopulateContext::GetTargetGeneratedPackage() const
{
	return Data.TargetGeneratedPackage;
}

void ICookPackageSplitter::FPopulateContext::ReportObjectToMove(UObject* Object)
{
	Data.ObjectsToMove.Add(Object);
}

void ICookPackageSplitter::FPopulateContext::ReportObjectsToMove(TConstArrayView<UObject*> Objects)
{
	Data.ObjectsToMove.Append(Objects);
}

void ICookPackageSplitter::FPopulateContext::ReportKeepReferencedPackage(UPackage* Package)
{
	Data.KeepReferencedPackages.Add(Package);
}

void ICookPackageSplitter::FPopulateContext::ReportKeepReferencedPackages(TConstArrayView<UPackage*> Packages)
{
	Data.KeepReferencedPackages.Append(Packages);
}

void ICookPackageSplitter::FPopulateContext::ReportSaveDependency(UE::Cook::FCookDependency CookDependency)
{
	Data.BuildResultDependencies.Add(UE::Cook::BuildResult::NAME_Save, MoveTemp(CookDependency));
}

bool ICookPackageSplitter::PopulateGeneratorPackage(UPackage* OwnerPackage, UObject* OwnerObject,
	const TArray<ICookPackageSplitter::FGeneratedPackageForPopulate>& GeneratedPackages, TArray<UObject*>& OutObjectsToMove,
	TArray<UPackage*>& OutKeepReferencedPackages)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	bDeprecatedVirtualCalledAsExpected = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
	return true;
}

bool ICookPackageSplitter::PreSaveGeneratorPackage(UPackage* OwnerPackage, UObject* OwnerObject,
	const TArray<FGeneratedPackageForPopulate>& PlaceholderPackages, TArray<UPackage*>& OutKeepReferencedPackages)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	bDeprecatedVirtualCalledAsExpected = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
	return true;
}

void ICookPackageSplitter::PostSaveGeneratorPackage(UPackage* OwnerPackage, UObject* OwnerObject)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	bDeprecatedVirtualCalledAsExpected = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

bool ICookPackageSplitter::PopulateGeneratedPackage(UPackage* OwnerPackage, UObject* OwnerObject,
	const FGeneratedPackageForPopulate& GeneratedPackage, TArray<UObject*>& OutObjectsToMove,
	TArray<UPackage*>& OutKeepReferencedPackages)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	bDeprecatedVirtualCalledAsExpected = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
	return true;
}

bool ICookPackageSplitter::PreSaveGeneratedPackage(UPackage* OwnerPackage, UObject* OwnerObject,
	const FGeneratedPackageForPopulate& GeneratedPackage, TArray<UPackage*>& OutKeepReferencedPackages)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	bDeprecatedVirtualCalledAsExpected = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
	return true;
}

void ICookPackageSplitter::PostSaveGeneratedPackage(UPackage* OwnerPackage, UObject* OwnerObject,
	const FGeneratedPackageForPopulate& GeneratedPackage)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	bDeprecatedVirtualCalledAsExpected = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

void ICookPackageSplitter::WarnIfDeprecatedVirtualNotCalled(const TCHAR* FunctionName)
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS;
	if (!bDeprecatedVirtualCalledAsExpected)
	{
		UE_LOGF(LogCook, Warning,
			"ICookPackageSplitter::%ls has been deprecated. Implement version that takes FPopulateContext instead.",
			FunctionName);
	}
	bDeprecatedVirtualCalledAsExpected = false;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS;
}

namespace UE::Cook::Private
{

static TLinkedList<FRegisteredCookPackageSplitter*>* GRegisteredCookPackageSplitterList = nullptr;

FRegisteredCookPackageSplitter::FRegisteredCookPackageSplitter()
: GlobalListLink(this)
{
	GlobalListLink.LinkHead(GetRegisteredList());
}

FRegisteredCookPackageSplitter::~FRegisteredCookPackageSplitter()
{
	GlobalListLink.Unlink();
}

TLinkedList<FRegisteredCookPackageSplitter*>*& FRegisteredCookPackageSplitter::GetRegisteredList()
{
	return GRegisteredCookPackageSplitterList;
}

void FRegisteredCookPackageSplitter::ForEach(TFunctionRef<void(FRegisteredCookPackageSplitter*)> Func)
{
	for (TLinkedList<FRegisteredCookPackageSplitter*>::TIterator It(GetRegisteredList()); It; It.Next())
	{
		Func(*It);
	}
}

}

#endif