// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BenchmarkProject.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "GenProfile.h"
#include "UObject/NameTypes.h"
#include "VerseProjectTypes.h"

enum class EBenchPackageKind : uint8
{
	Vni,
	Asset,
	User,
};

struct FBenchPackage
{
	FString Name;
	EBenchPackageKind Kind = EBenchPackageKind::User;
	TArray<int32> Dependencies;
	int32 NumFunctions = 0;
	int32 NumAssets = 0;

	// Asset packages are registered under "<Name>/Assets"; everything else under its plain name.
	FString GetContainerName() const;
	FString GetModuleName() const;
};

/**
 * Generates a varying-scale synthetic project (default profile: ~100 VNI / 50 asset / 50 user packages with a
 * depth-6 chain) in core/mid/leaf tiers. All packages are compiled from source (no external digests).
 */
class FBenchProject : public IBenchmarkProject
{
public:
	explicit FBenchProject(int32 Seed, const FGenProfile& Profile);

	//~ Begin IBenchmarkProject interface
	virtual const FString& GetName() const override
	{
		return Name;
	}
	AUTORTFM_DISABLE virtual TOptional<TSharedRef<ISolIdeSourceProject>> CreateSourceProject(const FBenchEdit& Edit, const TSharedRef<ISolarisIdeDiagnostics>& Diagnostics) const override;
	virtual FName GetEditTargetName() const override;
	virtual const TSet<FName>& GetSourcePackageNames() const override
	{
		return SourcePackageNames;
	}
	virtual const TSet<FName>& GetEditTargetDependents() const override
	{
		return EditTargetDependents;
	}
	virtual int32 GetPackageCount() const override
	{
		return Packages.Num();
	}
	virtual int32 GetFunctionCount() const override;
	virtual int32 GetAssetCount() const override;
	//~ End IBenchmarkProject interface

	// Builds the project with no edit applied, for histogram/inspection tools.
	FVerseProjectContainer BuildForInspection() const { return BuildProjectContainer(FBenchEdit{}); }

private:
	// Packages that transitively depend on the given package, excluding the package itself.
	TArray<int32> GetTransitiveDependents(int32 PackageIndex) const;
	FVerseProjectContainer BuildProjectContainer(const FBenchEdit& Edit) const;
	FVersePackageContainer MakeContainer(int32 PackageIndex, const FBenchEdit& Edit) const;
	FString MakeSource(const FBenchPackage& Package, const FBenchEdit& Edit) const;

	FGenProfile Profile;
	FString Name;
	TArray<FBenchPackage> Packages;
	int32 SharedPackageIndex = INDEX_NONE;
	TSet<FName> SourcePackageNames;
	TSet<FName> EditTargetDependents;
};
