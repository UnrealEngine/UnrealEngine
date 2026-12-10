// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BenchProject.h"

#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "VerseCodeEmitter.h"
#include "VerseVM/VVMPackageName.h"

namespace
{
constexpr int32 MaxDirectDependencies = 15;
const TCHAR* const NativeAssetPackageName = TEXT("Engine/VerseCompileBench");
const TCHAR* const NativeAssetModulePath = TEXT("/Verse.org/Tests/VerseCompileBench");

TArray<int32> SampleWithoutReplacement(FRandomStream& Random, const TArray<int32>& Pool, int32 Count)
{
	TArray<int32> Candidates = Pool;
	Count = FMath::Min(Count, Candidates.Num());
	TArray<int32> Result;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Pick = Random.RandRange(Index, Candidates.Num() - 1);
		Candidates.Swap(Index, Pick);
		Result.Add(Candidates[Index]);
	}
	return Result;
}

TArray<int32> Concatenate(const TArray<int32>& First, const TArray<int32>& Second)
{
	TArray<int32> Result = First;
	Result.Append(Second);
	return Result;
}

TArray<int32> MakeRange(int32 First, int32 Count)
{
	TArray<int32> Result;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Result.Add(First + Index);
	}
	return Result;
}
} // namespace

FString FBenchPackage::GetContainerName() const
{
	return Kind == EBenchPackageKind::Asset ? Name + TEXT("/Assets") : Name;
}

FString FBenchPackage::GetModuleName() const
{
	return TEXT("M_") + Name;
}

FBenchProject::FBenchProject(int32 Seed, const FGenProfile& InProfile)
	: Profile(InProfile)
{
	FRandomStream Random(Seed);
	check(Profile.NumUserCore >= 1);

	const int32 VniBaseFirst = 0;
	const int32 VniUpperFirst = VniBaseFirst + Profile.NumVniBase;
	const int32 AssetFirst = VniUpperFirst + Profile.NumVniUpper;
	const int32 CoreFirst = AssetFirst + Profile.NumAssetPackages;
	const int32 MidFirst = CoreFirst + Profile.NumUserCore;
	const int32 LeafFirst = MidFirst + Profile.NumUserMid;

	for (int32 Index = 0; Index < Profile.NumVniBase + Profile.NumVniUpper; ++Index)
	{
		FBenchPackage& Package = Packages.AddDefaulted_GetRef();
		Package.Name = FString::Printf(TEXT("V%03d"), Index);
		Package.Kind = EBenchPackageKind::Vni;
	}
	for (int32 Index = 0; Index < Profile.NumAssetPackages; ++Index)
	{
		FBenchPackage& Package = Packages.AddDefaulted_GetRef();
		Package.Name = FString::Printf(TEXT("A%03d"), Index);
		Package.Kind = EBenchPackageKind::Asset;
	}
	for (int32 Index = 0; Index < Profile.NumUserCore + Profile.NumUserMid + Profile.NumUserLeaf; ++Index)
	{
		FBenchPackage& Package = Packages.AddDefaulted_GetRef();
		Package.Name = FString::Printf(TEXT("U%03d"), Index);
		Package.Kind = EBenchPackageKind::User;
	}

	const TArray<int32> VniBase = MakeRange(VniBaseFirst, Profile.NumVniBase);
	const TArray<int32> VniAll = MakeRange(VniBaseFirst, Profile.NumVniBase + Profile.NumVniUpper);
	const TArray<int32> Assets = MakeRange(AssetFirst, Profile.NumAssetPackages);
	const TArray<int32> Core = MakeRange(CoreFirst, Profile.NumUserCore);
	const TArray<int32> Mid = MakeRange(MidFirst, Profile.NumUserMid);
	const TArray<int32> Leaf = MakeRange(LeafFirst, Profile.NumUserLeaf);

	for (int32 Index : MakeRange(VniUpperFirst, Profile.NumVniUpper))
	{
		Packages[Index].Dependencies = SampleWithoutReplacement(Random, VniBase, Random.RandRange(1, 4));
	}
	for (int32 Index : Core)
	{
		Packages[Index].Dependencies = SampleWithoutReplacement(Random, VniAll, Random.RandRange(3, 8));
	}
	for (int32 Index : Mid)
	{
		TArray<int32> Dependencies = SampleWithoutReplacement(Random, Core, Random.RandRange(1, 3));
		Dependencies = Concatenate(Dependencies, SampleWithoutReplacement(Random, VniAll, Random.RandRange(2, 6)));
		Packages[Index].Dependencies = MoveTemp(Dependencies);
	}
	for (int32 Index : Leaf)
	{
		TArray<int32> Dependencies = SampleWithoutReplacement(Random, Mid, Random.RandRange(1, 4));
		Dependencies = Concatenate(Dependencies, SampleWithoutReplacement(Random, Core, Random.RandRange(0, 2)));
		Dependencies = Concatenate(Dependencies, SampleWithoutReplacement(Random, Assets, 1));
		Dependencies = Concatenate(Dependencies, SampleWithoutReplacement(Random, VniAll, Random.RandRange(1, 5)));
		Dependencies.SetNum(FMath::Min(Dependencies.Num(), MaxDirectDependencies));
		Packages[Index].Dependencies = MoveTemp(Dependencies);
	}

	const auto FindByName = [this](const TCHAR* PackageName)
	{
		const int32 Found = Packages.IndexOfByPredicate([PackageName](const FBenchPackage& Package) { return Package.Name == PackageName; });
		check(Found != INDEX_NONE);
		return Found;
	};
	const auto HasPackage = [this](const TCHAR* N){ return Packages.IndexOfByPredicate([N](const FBenchPackage& P){ return P.Name == N; }) != INDEX_NONE; };
	const auto EnsureDependency = [this](int32 PackageIndex, int32 DependencyIndex)
	{
		TArray<int32>& Dependencies = Packages[PackageIndex].Dependencies;
		if (DependencyIndex != PackageIndex && !Dependencies.Contains(DependencyIndex))
		{
			Dependencies.Insert(DependencyIndex, 0);
			Dependencies.SetNum(FMath::Min(Dependencies.Num(), MaxDirectDependencies));
		}
	};

	// Worst-case depth-6 chain: U049 -> U039 -> U019 -> U009 -> V099 -> V000.
	if (HasPackage(TEXT("U049")) && HasPackage(TEXT("U039"))) { EnsureDependency(FindByName(TEXT("U049")), FindByName(TEXT("U039"))); }
	if (HasPackage(TEXT("U039")) && HasPackage(TEXT("U019"))) { EnsureDependency(FindByName(TEXT("U039")), FindByName(TEXT("U019"))); }
	if (HasPackage(TEXT("U019")) && HasPackage(TEXT("U009"))) { EnsureDependency(FindByName(TEXT("U019")), FindByName(TEXT("U009"))); }
	if (HasPackage(TEXT("U009")) && HasPackage(TEXT("V099"))) { EnsureDependency(FindByName(TEXT("U009")), FindByName(TEXT("V099"))); }
	if (HasPackage(TEXT("V099")) && HasPackage(TEXT("V000"))) { EnsureDependency(FindByName(TEXT("V099")), FindByName(TEXT("V000"))); }

	// Make a widely shared core dependency so edits to it have many transitive dependents. U005 is a convenient choice
	// in profiles with enough core packages, but in smaller profiles (e.g. "small", NumUserCore=3) it falls into the mid
	// tier; fall back to the last core package there rather than editing a mid-tier target.
	const int32 LastCorePackageIndex = CoreFirst + Profile.NumUserCore - 1;
	const int32 U005Index = HasPackage(TEXT("U005")) ? FindByName(TEXT("U005")) : INDEX_NONE;
	SharedPackageIndex = (U005Index >= CoreFirst && U005Index <= LastCorePackageIndex) ? U005Index : LastCorePackageIndex;
	for (int32 MidOffset = 0; MidOffset < Mid.Num(); MidOffset += 2)
	{
		EnsureDependency(Mid[MidOffset], SharedPackageIndex);
	}

	for (FBenchPackage& Package : Packages)
	{
		switch (Package.Kind)
		{
		case EBenchPackageKind::Vni:
			Package.NumFunctions = Random.RandRange(30, 120);
			break;
		case EBenchPackageKind::User:
			Package.NumFunctions = Random.RandRange(30, 150);
			break;
		case EBenchPackageKind::Asset:
			Package.NumAssets = Random.RandRange(15, 40);
			break;
		}
	}

	// Include the profile in the name so running several profiles with the same seed into one output directory writes
	// to distinct JSON files (the results filename is derived from this name) instead of overwriting each other.
	Name = FString::Printf(TEXT("Synthetic-%s-seed%d"), Profile.Name, Seed);
	for (const FBenchPackage& Package : Packages)
	{
		SourcePackageNames.Add(FName(Package.GetContainerName()));
	}
	for (const int32 DependentIndex : GetTransitiveDependents(SharedPackageIndex))
	{
		EditTargetDependents.Add(FName(Packages[DependentIndex].GetContainerName()));
	}
}

FName FBenchProject::GetEditTargetName() const
{
	return FName(Packages[SharedPackageIndex].GetContainerName());
}

FVerseProjectContainer FBenchProject::BuildProjectContainer(const FBenchEdit& Edit) const
{
	FVerseProjectContainer ProjectContainer;
	ProjectContainer.Packages.Reserve(Packages.Num());
	for (int32 PackageIndex = 0; PackageIndex < Packages.Num(); ++PackageIndex)
	{
		const FBenchEdit PackageEdit = PackageIndex == SharedPackageIndex ? Edit : FBenchEdit();
		ProjectContainer.Packages.Add(MakeContainer(PackageIndex, PackageEdit));
	}
	return ProjectContainer;
}

AUTORTFM_DISABLE TOptional<TSharedRef<ISolIdeSourceProject>> FBenchProject::CreateSourceProject(const FBenchEdit& Edit, const TSharedRef<ISolarisIdeDiagnostics>& Diagnostics) const
{
	const FVerseProjectContainer ProjectContainer = BuildProjectContainer(Edit);
	return ISolarisModule::Get().CreateProjectSource(
		TEXT("VerseCompileBenchSynthetic"), ISolarisModule::EBuildMode::Incremental, Diagnostics, &ProjectContainer);
}

TArray<int32> FBenchProject::GetTransitiveDependents(int32 PackageIndex) const
{
	TArray<int32> Dependents;
	for (int32 CandidateIndex = 0; CandidateIndex < Packages.Num(); ++CandidateIndex)
	{
		TSet<int32> Visited;
		TArray<int32> Stack = Packages[CandidateIndex].Dependencies;
		while (!Stack.IsEmpty())
		{
			const int32 Current = Stack.Pop();
			bool bAlreadyVisited = false;
			Visited.Add(Current, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}
			Stack.Append(Packages[Current].Dependencies);
		}
		if (Visited.Contains(PackageIndex))
		{
			Dependents.Add(CandidateIndex);
		}
	}
	return Dependents;
}

FString FBenchProject::MakeSource(const FBenchPackage& Package, const FBenchEdit& Edit) const
{
	// MakeSource is now only called for asset packages (user/VNI packages are generated by EmitPackageFiles).
	FString Source;
	Source.Reserve(8 * 1024);

	Source += TEXT("using { /Verse.org/Native }\n");
	Source += FString::Printf(TEXT("using { %s }\n"), NativeAssetModulePath);
	for (int32 AssetIndex = 0; AssetIndex < Package.NumAssets; ++AssetIndex)
	{
		Source += FString::Printf(
			TEXT("%s_Asset%d_asset<epic_internal>:asset = MakeAsset((%s:)asset, \"/%s/Asset%d\")\n"),
			*Package.Name, AssetIndex, NativeAssetModulePath, *Package.Name, AssetIndex);
	}
	return Source;
}

FVersePackageContainer FBenchProject::MakeContainer(int32 PackageIndex, const FBenchEdit& Edit) const
{
	const FBenchPackage& Package = Packages[PackageIndex];

	FVersePackageContainer Container;
	Container.Name = Package.GetContainerName();
	Container.DirPath = TEXT("/generated_in_memory/");
	Container.PackageType = Verse::FPackageName::GetPackageType(*Container.Name);
	Container.Settings.VerseScope = EVersePackageScope::InternalUser;
	Container.Settings.VersePath = TEXT("/") + Package.Name;
	if (Package.Kind == EBenchPackageKind::Vni)
	{
		// A non-empty destination directory is what marks a package as allowing native bindings.
		Container.Settings.VniDestDir = TEXT("Dummy");
	}

	if (Package.Kind == EBenchPackageKind::Asset)
	{
		Container.Settings.DependencyPackages.Add(NativeAssetPackageName);
	}
	else
	{
		for (const int32 DependencyIndex : Package.Dependencies)
		{
			Container.Settings.DependencyPackages.Add(Packages[DependencyIndex].GetContainerName());
		}
		// Rich-body profiles emit <localizes>:message definitions; the `message` type lives in the Verse
		// standard library (/Verse.org/Verse), which bare synthetic packages don't implicitly depend on.
		// Declare it so the Localization phase has real work. Gated on bRichBodies so graph-only is unchanged.
		if (Profile.bRichBodies)
		{
			Container.Settings.DependencyPackages.Add(TEXT("Verse/Verse"));
			// Rich-body profiles also emit @editable members; the `editable` attribute lives in the Simulation
			// metadata package, which the bench already loads natively at startup. Declare the dependency so the
			// attribute resolves. Gated on bRichBodies so graph-only is unchanged.
			Container.Settings.DependencyPackages.Add(TEXT("VerseSimulationMetadata/VerseSimulationMetadata"));
		}
	}

	if (Package.Kind == EBenchPackageKind::Asset)
	{
		FVerseSourceFile SourceFile;
		SourceFile.Filename = Container.DirPath + Package.Name + TEXT(".verse");
		const FTCHARToUTF8 Utf8Source(*MakeSource(Package, Edit));
		SourceFile.SetSourceCode(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8Source.Get()), Utf8Source.Length()));
		Container.SourceFiles.Add(MoveTemp(SourceFile));
	}
	else
	{
		FEmitPackageInfo Info;
		for (const int32 DependencyIndex : Package.Dependencies)
		{
			if (Packages[DependencyIndex].Kind != EBenchPackageKind::Asset)
			{
				Info.DependencyModules.Add(Packages[DependencyIndex].GetModuleName());
			}
		}
		Info.DefBudget = Package.NumFunctions;
		Info.bIsEditTarget = (PackageIndex == SharedPackageIndex);

		// Deterministic per-package RNG so each package's files are stable and independent of iteration order.
		FRandomStream PackageRandom(PackageIndex * 2654435761u);
		for (FEmittedFile& Emitted : EmitPackageFiles(Profile, Info, Edit, PackageRandom))
		{
			FVerseSourceFile SourceFile;
			// Disambiguate files across packages (which share DirPath) by fusing the package name into the first
			// path segment with '_' rather than a '/'. A '/' would make the package name a folder-level submodule
			// that defaults to internal access, blocking cross-package calls into File0; '_' keeps File0 a direct
			// public member of the package root while deeper Sub*/ segments still nest as submodules.
			SourceFile.Filename = Container.DirPath + Package.Name + TEXT("_") + Emitted.RelativePath;
			const FTCHARToUTF8 Utf8(*Emitted.Source);
			SourceFile.SetSourceCode(TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
			Container.SourceFiles.Add(MoveTemp(SourceFile));
		}
	}
	return Container;
}

int32 FBenchProject::GetFunctionCount() const
{
	int32 Total = 0;
	for (const FBenchPackage& Package : Packages)
	{
		Total += Package.NumFunctions;
	}
	return Total;
}

int32 FBenchProject::GetAssetCount() const
{
	int32 Total = 0;
	for (const FBenchPackage& Package : Packages)
	{
		Total += Package.NumAssets;
	}
	return Total;
}
