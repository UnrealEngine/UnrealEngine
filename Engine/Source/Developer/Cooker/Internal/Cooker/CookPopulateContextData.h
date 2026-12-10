// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Cooker/BuildResultDependenciesMap.h"
#include "CookPackageSplitter.h"

class UObject;
class UPackage;

namespace UE::Cook::CookPackageSplitter
{

/** Data necessary to support the ICookPackageSplitter::FPopulateContext interface. */
struct FPopulateContextData
{
	TArray<UPackage*> KeepReferencedPackages;
	TArray<UObject*> ObjectsToMove;
	FBuildResultDependenciesMap BuildResultDependencies;
	TConstArrayView<ICookPackageSplitter::FGeneratedPackageForPopulate> GeneratedPackages;
	UPackage* OwnerPackage = nullptr;
	UObject* OwnerObject = nullptr;
	const ICookPackageSplitter::FGeneratedPackageForPopulate* TargetGeneratedPackage = nullptr;
};

} // namespace UE::Cook::CookPackageSplitter

#endif
