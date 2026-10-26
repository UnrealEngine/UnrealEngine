// Copyright Epic Games, Inc. All Rights Reserved.

#include "Algo/Compare.h"
#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "Misc/VersePath.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Tuple.h"
#include "Verse/VersePathRegistry.h"

#include "TestCommon/Expectations.h"
#include "TestHarness.h"

using EAccess = EVerseAccessLevel;

class FVersePathRegistryTestsBase
{
public:

	void VerifyAppendEvents(const UE::VersePathRegistry::FVersePathRegistry& Registry, const UE::VersePathRegistry::FRegistryEvents& Events,
		const TArrayView<const UE::Core::FWeakVersePath> PathsToAdd, const TArrayView<const UE::Core::FWeakVersePath> PathsToRemove = {}, const TArrayView<const UE::Core::FWeakVersePath> PathsToUpdate = {},
		const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToRemove = {}, const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToUpdate = {});

	void RunBuilderTests();
	void RunAccessibilityTests();
	void RunDerivedDataParityTests();
	void RunScopedAncestorParityTests();
	void RunSharedPathAcrossBuildersTests();
	void RunEpicInternalScopeTests();
	void RunArchiveSerializationTests();
	void RunBatchAppendDependencyOrderTests();
	void RunSharedModuleReferenceCountingTests();
	void RunPathKindChangeOnReRegistrationTests();
	void RunRegisterUnregisterTests();
	void RunEditorIgnoreAccessSpecifiersTests();
	void RunSerializedPathIndexTests();
	void RunSerializedPathStabilityTests();
	void RunSerializedPathLoadResaveTests();
	void RunSerializedPathOverwriteStabilityTests();
	void RunSerializedPathResetClearsCacheTests();
};

void FVersePathRegistryTestsBase::VerifyAppendEvents(const UE::VersePathRegistry::FVersePathRegistry& Registry, const UE::VersePathRegistry::FRegistryEvents& Events,
	const TArrayView<const UE::Core::FWeakVersePath> PathsToAdd, const TArrayView<const UE::Core::FWeakVersePath> PathsToRemove, const TArrayView<const UE::Core::FWeakVersePath> PathsToUpdate,
	const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToRemove, const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToUpdate)
{
	using namespace UE::VersePathRegistry;

	if (TestEqual(TEXT("Expected added path events"), Events.AddedPaths.Num(), PathsToAdd.Num()))
	{
		for (FPathHandle AddedPathHandle : Events.AddedPaths)
		{
			FPathData AddedPath;
			TestTrue(TEXT("Added handles should be valid"), Registry.IsValidHandle(AddedPathHandle));
			TestTrue(TEXT("Expect to be able to find added path data by event path handle"), Registry.TryGetPathData(AddedPathHandle, AddedPath));
			TestTrue(TEXT("Expect added path data to match something that was added via builder"), PathsToAdd.Contains(AddedPath.Path));
		}
	}

	if (TestEqual(TEXT("Expected removed path events"), Events.RemovedPaths.Num(), PathsToRemove.Num()))
	{
		for (const TPair<FPathHandle, UE::Core::FStrongVersePath>& Pair : Events.RemovedPaths)
		{
			const FPathHandle RemovedPathHandle = Pair.Key;
			const UE::Core::FStrongVersePath& RemovedPath = Pair.Value;
			FPathData RemovedPathData;
			TestTrue(TEXT("Expected to be able to find removed handle from registry"), PathHandlesToRemove.Contains(RemovedPathHandle));
			TestFalse(TEXT("Removed handles should not be valid"), Registry.IsValidHandle(RemovedPathHandle));
			TestFalse(TEXT("Expect to not be able to find a removed path data by event path handle"), Registry.TryGetPathData(RemovedPathHandle, RemovedPathData));
			TestEqual(TEXT("Expect to not be able to find a removed path by event path"), Registry.FindPath(RemovedPath), FPathHandle::Null);
		}
	}
	
	if (TestEqual(TEXT("Expected updated path events"), Events.UpdatedPaths.Num(), PathsToUpdate.Num()))
	{
		for (TPair<FPathHandle, FPathHandle> UpdatedPathPair : Events.UpdatedPaths)
		{
			FPathData UpdatedPath;
			const FPathHandle OldHandle = UpdatedPathPair.Key;
			TestTrue(TEXT("Expected to be able to find old updated handle from registry"), PathHandlesToUpdate.Contains(OldHandle));
			TestFalse(TEXT("Old updated handles should not be valid"), Registry.IsValidHandle(OldHandle));
			TestFalse(TEXT("Expect to not be able to find a an old updated path data by event path handle"), Registry.TryGetPathData(OldHandle, UpdatedPath));

			const FPathHandle NewHandle = UpdatedPathPair.Value;
			TestTrue(TEXT("New updated handles should be valid"), Registry.IsValidHandle(NewHandle));
			TestTrue(TEXT("Expect to be able to find added path data by event path handle"), Registry.TryGetPathData(NewHandle, UpdatedPath));
			TestTrue(TEXT("Expect added path data to match something that was added via builder"), PathsToUpdate.Contains(UpdatedPath.Path));
		}
	}
};

void FVersePathRegistryTestsBase::RunBuilderTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	auto VerifyBuilderPathsAreRegistered = [](const FVersePathRegistry& Registry, const FRegistryBuilder& RegistryBuilder)
		{
			for (const FRegistryBuilder::FPathDesc& Desc : RegistryBuilder.PathDescs)
			{
				FPathData PathData;
				TestTrue(TEXT("Expected to find registered path data"), Registry.TryGetPathData(Desc.Path, PathData));
				TestEqual(TEXT("Expected paths to match"), PathData.Path, Desc.Path.ToWeak());
				TestEqual(TEXT("Expected Kinds to match"), PathData.Kind, Desc.Kind);

				if (TestEqual(TEXT("Expected Parents to match"), PathData.Parent.IsNull(), !Desc.Parent.IsValidHandle()) && Desc.Parent)
				{
					FPathData ParentPathData;
					TestTrue(TEXT("Expected to find registered parent data"), Registry.TryGetPathData(Desc.Parent, ParentPathData));
					TestEqual(TEXT("Expected Parent paths to match"), ParentPathData.Path, Desc.Parent.ToWeak());
				}
			}
		};

	auto VerifySubset = [](const FRegistryBuilder& Superset, const FRegistryBuilder& Subset)
		{
			for (const FRegistryBuilder::FPathDesc& SubsetDesc : Subset.PathDescs)
			{
				FRegistryBuilder::FPathDesc SupersetDesc;
				if (TestTrue(TEXT("Expected to find registered path data"), Superset.Find(SubsetDesc.Path, SupersetDesc)))
				{
					TestEqual(TEXT("Expected paths to match"), SubsetDesc.Path, SupersetDesc.Path);
					TestEqual(TEXT("Expected Kinds to match"), SubsetDesc.Kind, SupersetDesc.Kind);
				}
			}
		};

	// Confirm that we can maintain builder per package and use those to rebuild a registry
	const FStrongVersePath PackageA_ClassPath("/verse.org/Class");
	const FStrongVersePath PackageA_ClassDataPath("/verse.org/Class/Data");
	const FStrongVersePath PackageA_ClassFunctionPath("/verse.org/Class/Function");
	const FStrongVersePath PackageA_ModulePath("/verse.org/Module");
	const FStrongVersePath PackageA_ModuleFunctionPath("/verse.org/Module/Function");

	// Theoretically, Verse won't let users publish code where two packages define the same verse paths. However,
	// this isn't restricted by the language or compilation toolchain, and Epic internally does provide packages 
	// with overlapping paths (i.e. two packages that define the same module) so the registry needs to support this 
	// usecase, even if it will be minimalized in the future.
	const FStrongVersePath SharedRootModulePath("/verse.org");
	const FStrongVersePath SharedModulePath("/verse.org/SharedModule");

	const FStrongVersePath PackageA_SharedModuleSubModulePath("/verse.org/SharedModule/PackageASubModule");
	const FStrongVersePath PackageA_SharedModuleSubModuleClassPath("/verse.org/SharedModule/PackageASubModule/Class");
	const FStrongVersePath PackageA_SharedModuleFunctionPath("/verse.org/SharedModule/PackageAFunction");
	const FStrongVersePath PackageA_SharedModuleClassPath("/verse.org/SharedModule/PackageAClass");
	const FStrongVersePath PackageA_SharedModuleClassDataPath("/verse.org/SharedModule/PackageAClass/Data");

	FRegistryBuilder PackageABuilder(TEXT("PackageA"));
	{
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { SharedRootModulePath }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_ClassPath }, .Parent { SharedRootModulePath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_ClassDataPath }, .Parent { PackageA_ClassPath }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_ClassFunctionPath }, .Parent { PackageA_ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal }));

		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_ModulePath }, .Parent { SharedRootModulePath }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_ModuleFunctionPath }, .Parent { PackageA_ModulePath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal }));

		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { SharedModulePath }, .Parent { SharedRootModulePath }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_SharedModuleSubModulePath }, .Parent { SharedModulePath }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_SharedModuleSubModuleClassPath }, .Parent { PackageA_SharedModuleSubModulePath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal }));

		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_SharedModuleFunctionPath }, .Parent { SharedModulePath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_SharedModuleClassPath }, .Parent { SharedModulePath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageABuilder.RegisterPath(
			{ .Path { PackageA_SharedModuleClassDataPath }, .Parent { PackageA_SharedModuleClassPath }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal }));
	}

	const FStrongVersePath PackageB_ClassPath("/verse.org/ClassB");
	const FStrongVersePath PackageB_ClassDataPath("/verse.org/ClassB/Data");
	const FStrongVersePath PackageB_ClassFunctionPath("/verse.org/ClassB/Function");
	const FStrongVersePath PackageB_ModulePath("/verse.org/ModuleB");
	const FStrongVersePath PackageB_ModuleFunctionPath("/verse.org/ModuleB/Function");

	const FStrongVersePath PackageB_SharedModuleSubModulePath("/verse.org/SharedModule/PackageBSubModule");
	const FStrongVersePath PackageB_SharedModuleSubModuleClassPath("/verse.org/SharedModule/PackageBSubModule/Class");
	const FStrongVersePath PackageB_SharedModuleFunctionPath("/verse.org/SharedModule/PackageBFunction");
	const FStrongVersePath PackageB_SharedModuleClassPath("/verse.org/SharedModule/PackageBClass");
	const FStrongVersePath PackageB_SharedModuleClassDataPath("/verse.org/SharedModule/PackageBClass/Data");

	FRegistryBuilder PackageBBuilder(TEXT("PackageB"));
	{
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { SharedRootModulePath }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_ClassPath }, .Parent { SharedRootModulePath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_ClassDataPath }, .Parent { PackageB_ClassPath }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_ClassFunctionPath }, .Parent { PackageB_ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal }));

		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_ModulePath }, .Parent { SharedRootModulePath }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_ModuleFunctionPath }, .Parent { PackageB_ModulePath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal }));

		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { SharedModulePath }, .Parent { SharedRootModulePath }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_SharedModuleSubModulePath }, .Parent { SharedModulePath }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_SharedModuleSubModuleClassPath }, .Parent { PackageB_SharedModuleSubModulePath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal }));

		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_SharedModuleFunctionPath }, .Parent { SharedModulePath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_SharedModuleClassPath }, .Parent { SharedModulePath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal }));
		TestTrue(TEXT("Expect path registration to succeed"), PackageBBuilder.RegisterPath(
			{ .Path { PackageB_SharedModuleClassDataPath }, .Parent { PackageB_SharedModuleClassPath }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal }));
	}

	{
		FRegistryEvents Events;
		FVersePathRegistry Registry;
		{
			Registry.RegisterPackagePaths(PackageABuilder, &Events);
			VerifyBuilderPathsAreRegistered(Registry, PackageABuilder);

			TArray<const FWeakVersePath> ExpectedAddedPackages =
			{
				PackageA_ClassPath, PackageA_ClassDataPath, PackageA_ClassFunctionPath,
				PackageA_ModulePath, PackageA_ModuleFunctionPath,
				SharedRootModulePath, SharedModulePath,
				PackageA_SharedModuleSubModulePath, PackageA_SharedModuleSubModuleClassPath, PackageA_SharedModuleFunctionPath,
				PackageA_SharedModuleClassPath, PackageA_SharedModuleClassDataPath
			};
			VerifyAppendEvents(Registry, Events, ExpectedAddedPackages);

			// Register the same package on top of the same registry should produce the same results
			Registry.RegisterPackagePaths(PackageABuilder, &Events);
			VerifyBuilderPathsAreRegistered(Registry, PackageABuilder);
			TestEqual(TEXT("Expected to have the exact same number of paths registered as the builder."), Registry.Num(), PackageABuilder.Num());
		}
	}

	// Appending two package builders in different orders shouldn't matter when rebuilding a registry from builders
	{
		FRegistryEvents Events;
		FVersePathRegistry RegistryAThenB;
		{
			RegistryAThenB.RegisterPackagePaths(PackageABuilder, &Events);
			VerifyBuilderPathsAreRegistered(RegistryAThenB, PackageABuilder);

			TArray<const FWeakVersePath> ExpectedAddedPackages =
			{
				PackageA_ClassPath, PackageA_ClassDataPath, PackageA_ClassFunctionPath,
				PackageA_ModulePath, PackageA_ModuleFunctionPath,
				SharedRootModulePath, SharedModulePath,
				PackageA_SharedModuleSubModulePath, PackageA_SharedModuleSubModuleClassPath, PackageA_SharedModuleFunctionPath,
				PackageA_SharedModuleClassPath, PackageA_SharedModuleClassDataPath
			};
			VerifyAppendEvents(RegistryAThenB, Events, ExpectedAddedPackages);
		}
		{
			RegistryAThenB.RegisterPackagePaths(PackageBBuilder, &Events);
			VerifyBuilderPathsAreRegistered(RegistryAThenB, PackageBBuilder);
			TArray<const FWeakVersePath> ExpectedAddedPackages =
			{
				PackageB_ClassPath, PackageB_ClassDataPath, PackageB_ClassFunctionPath,
				PackageB_ModulePath, PackageB_ModuleFunctionPath,
				// SharedRootModulePath, SharedModulePath, <-- Should already have been registered
				PackageB_SharedModuleSubModulePath, PackageB_SharedModuleSubModuleClassPath, PackageB_SharedModuleFunctionPath,
				PackageB_SharedModuleClassPath, PackageB_SharedModuleClassDataPath
			};
			TArray<const FWeakVersePath> ExpectedRemovedPackages = { };
			TArray<const FWeakVersePath> ExpectedUpdatedPackages = { };
			VerifyAppendEvents(RegistryAThenB, Events, ExpectedAddedPackages, ExpectedRemovedPackages, ExpectedUpdatedPackages);

			// Since we expect no packages to have been removed, ensure we still have all the first builders packages in the registry
			VerifyBuilderPathsAreRegistered(RegistryAThenB, PackageABuilder);
		}

		FVersePathRegistry RegistryBThenA;
		{
			RegistryBThenA.RegisterPackagePaths(PackageBBuilder, &Events);
			VerifyBuilderPathsAreRegistered(RegistryBThenA, PackageBBuilder);

			TArray<const FWeakVersePath> ExpectedAddedPackages =
			{
				PackageB_ClassPath, PackageB_ClassDataPath, PackageB_ClassFunctionPath,
				PackageB_ModulePath, PackageB_ModuleFunctionPath,
				SharedRootModulePath, SharedModulePath,
				PackageB_SharedModuleSubModulePath, PackageB_SharedModuleSubModuleClassPath, PackageB_SharedModuleFunctionPath,
				PackageB_SharedModuleClassPath, PackageB_SharedModuleClassDataPath
			};
			VerifyAppendEvents(RegistryBThenA, Events, ExpectedAddedPackages);
		}
		{
			RegistryBThenA.RegisterPackagePaths(PackageABuilder, &Events);
			VerifyBuilderPathsAreRegistered(RegistryBThenA, PackageABuilder);
			TArray<const FWeakVersePath> ExpectedAddedPackages =
			{
				PackageA_ClassPath, PackageA_ClassDataPath, PackageA_ClassFunctionPath,
				PackageA_ModulePath, PackageA_ModuleFunctionPath,
				// SharedRootModulePath, SharedModulePath, <-- Should already have been registered
				PackageA_SharedModuleSubModulePath, PackageA_SharedModuleSubModuleClassPath, PackageA_SharedModuleFunctionPath,
				PackageA_SharedModuleClassPath, PackageA_SharedModuleClassDataPath
			};
			TArray<const FWeakVersePath> ExpectedRemovedPackages = { };
			TArray<const FWeakVersePath> ExpectedUpdatedPackages =	{ };
			VerifyAppendEvents(RegistryBThenA, Events, ExpectedAddedPackages, ExpectedRemovedPackages, ExpectedUpdatedPackages);

			// Since we expect no packages to have been removed, ensure we still have all the first builders packages in the registry
			VerifyBuilderPathsAreRegistered(RegistryBThenA, PackageBBuilder);
		}

		if (TestEqual(TEXT("The order of appends should not affect the final path count"), RegistryAThenB.Num(), RegistryBThenA.Num()))
		{
			for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : RegistryAThenB.PathToPathDataIndex)
			{
				const UE::Core::FStrongVersePath& PathA = Pair.Key;
				const FPathData& PathDataA = RegistryAThenB.PathDatas[Pair.Value];

				FPathData PathDataB;
				if (TestTrue(TEXT("Expected to find registered path data"), RegistryBThenA.TryGetPathData(PathA, PathDataB)))
				{
					TestEqual(TEXT("Expected Path to match"), PathDataA.Path, PathDataB.Path);
					TestEqual(TEXT("Expected Kind to match"), PathDataA.Kind, PathDataB.Kind);
					TestEqual(TEXT("Expected ReadAccess to match"), PathDataA.ReadAccess, PathDataB.ReadAccess);
					TestEqual(TEXT("Expected WriteAccess to match"), PathDataA.WriteAccess, PathDataB.WriteAccess);
					TestEqual(TEXT("Expected ConstructorAccess to match"), PathDataA.ConstructorAccess, PathDataB.ConstructorAccess);

					if (TestEqual(TEXT("Expected Parent nullness to match"), PathDataA.Parent.IsNull(), PathDataB.Parent.IsNull()) && !PathDataA.Parent.IsNull())
					{
						FPathData ParentDataA;
						TestTrue(TEXT("Expected to find registered parent path data"), RegistryAThenB.TryGetPathData(PathDataA.Parent, ParentDataA));
						FPathData ParentDataB;
						TestTrue(TEXT("Expected to find registered parent path data"), RegistryBThenA.TryGetPathData(PathDataB.Parent, ParentDataB));
						TestEqual(TEXT("Expected Path to match"), ParentDataA.Path, ParentDataB.Path);
						TestEqual(TEXT("Expected Kind to match"), ParentDataA.Kind, ParentDataB.Kind);
						TestEqual(TEXT("Expected ReadAccess to match"), ParentDataA.ReadAccess, ParentDataB.ReadAccess);
						TestEqual(TEXT("Expected WriteAccess to match"), ParentDataA.WriteAccess, ParentDataB.WriteAccess);
						TestEqual(TEXT("Expected ConstructorAccess to match"), ParentDataA.ConstructorAccess, ParentDataB.ConstructorAccess);
						TestEqual(TEXT("Expected Parent to match"), ParentDataA.Parent.IsNull(), ParentDataB.Parent.IsNull());
					}
				}
			}
		}

		FRegistryBuilder ExportsA(TEXT("PackageA")), ExportsB(TEXT("PackageB"));
		RegistryAThenB.Export(RegistryAThenB.FindPath(PackageA_ClassPath), ExportsA);
		RegistryAThenB.Export(RegistryAThenB.FindPath(PackageA_ModulePath), ExportsA);
		RegistryAThenB.Export(RegistryAThenB.FindPath(PackageB_ClassPath), ExportsB);
		RegistryAThenB.Export(RegistryAThenB.FindPath(PackageB_ModulePath), ExportsB);

		VerifySubset(PackageABuilder, ExportsA);
		VerifySubset(PackageBBuilder, ExportsB);
	}
}

void FVersePathRegistryTestsBase::RunAccessibilityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	struct FAccessibilityTestCase
	{
		struct FTest
		{
			FStrongVersePath Context;
			FStrongVersePath Target;
			TOptional<bool> bCanRead;
			TOptional<bool> bCanWrite;
			TOptional<bool> bCanConstruct;
		};
		TArray<FRegistryBuilder::FPathDesc> RegisteredPaths;
		TArray<FTest> Tests;
	};

	TArray<FAccessibilityTestCase> TestCases =
	{
		{
			.RegisteredPaths =
			{
				/*
					A := class:
						myMember<public>:int
					B := class:
						myFunction(param:A):int=
							param.myMember
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/A/myMember" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/B/myFunction" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
				{ .Context { "/verse.org/B/myFunction" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					A := class:
						myMember<private>:int = 7
					B := class(A):
						myFunction():int=
							myMember1
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/A/myMember" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private  },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper { "/verse.org/A" }, },
				{ .Path { "/verse.org/B/myFunction" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
				{ .Context { "/verse.org/B/myFunction" }, .Target { "/verse.org/A/myMember" }, .bCanRead = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					A := class:
						myMember<private>:int = 7
					B := class(A):
						myFunction():int=
							myMember
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/A/myMember" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper { "/verse.org/A" },  },
				{ .Path { "/verse.org/B/myFunction" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
				{ .Context { "/verse.org/B/myFunction" }, .Target { "/verse.org/A/myMember" }, .bCanRead = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					A := class:
						myFunction<private>():int=
							5
					B := class(A):
						myFunction():int=
							myFunction()
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/A/myFunction" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Private },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper { "/verse.org/A" }, },
				{ .Path { "/verse.org/B/myFunction" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/myFunction" }, .bCanRead = true },
				{ .Context { "/verse.org/B/myFunction" }, .Target { "/verse.org/A/myFunction" }, .bCanRead = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					A := class:
						myMember<protected>:int = 7
					B := class(A):
						myFunction():int=
							myMember
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/A/myMember" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Protected },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper { "/verse.org/A" },  },
				{ .Path { "/verse.org/B/myFunction" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
				{ .Context { "/verse.org/B/myFunction" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
			}
		},
		{
		    .RegisteredPaths = 
		    {
		        /*
		            A := class:
		                myMember<protected>:int = 8
		            B := class:
		                myFunction(param:A):int=
		                    param.myMember
		        */
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
		        { .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
		        { .Path { "/verse.org/A/myMember" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Protected },
		        { .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/B/myFunction" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		    },
		    .Tests = 
		    {
		        { .Context { "/verse.org/A" }, .Target { "/verse.org/A/myMember" }, .bCanRead = true },
		        { .Context { "/verse.org/B/myFunction" }, .Target { "/verse.org/A/myMember" }, .bCanRead = false },
		    }
		},
		{
			.RegisteredPaths =
			{
				/*
					vmodule(X):
						snippet:
							A := class:
								# default access := internal
								myMember:int
							B := class:
								myFunction(a:A):int=
									a.myMember
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal,  },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal},
				{ .Path { "/verse.org/X/A/myMember" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/B" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, },
				{ .Path { "/verse.org/X/B/myFunction" }, .Parent { "/verse.org/X/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/A" }, .bCanRead = true },
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/B" }, .bCanRead = true },
				{ .Context { "/verse.org/X/A" }, .Target { "/verse.org/X/A/myMember" }, .bCanRead = true },
				{ .Context { "/verse.org/X/B/myFunction" }, .Target { "/verse.org/X/A/myMember" }, .bCanRead = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					vmodule(X):
						snippet:
							A<public> := class:
								# default access := internal
								myMember:int
					vmodule(Y):
						snippet:
							using{X}
							B := class:
								myFunction(a:A):int=
									a.myMember
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A/myMember" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B/myFunction" }, .Parent { "/verse.org/Y/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/A" }, .bCanRead = true },
				{ .Context { "/verse.org/Y" }, .Target { "/verse.org/Y/B" }, .bCanRead = true },
				{ .Context { "/verse.org/Y/B/myFunction" }, .Target { "/verse.org/X/A/myMember" }, .bCanRead = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					vmodule(X):
						snippet:
							A := class:
								# default access := internal
								myFunction():int=
									5
							B := class(A):
								myOtherFunction():int=
									myFunction()
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A/myFunction" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/B" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper { "/verse.org/X/A" } },
				{ .Path { "/verse.org/X/B/myOtherFunction" }, .Parent { "/verse.org/X/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/A" }, .bCanRead = true },
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/B" }, .bCanRead = true },
				{ .Context { "/verse.org/X/B/myOtherFunction" }, .Target { "/verse.org/X/A/myFunction" }, .bCanRead = true },
			}
		},
		// Scoped tests
		{
			.RegisteredPaths =
			{
				/*
					A<public> := module:
						class_in_A<public> := class:
							myB<private>:B.class_in_B = B.class_in_B{}
					B<public> := module:
						class_in_B<scoped{A}> := class:
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/A/class_in_A" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/A/class_in_A/myB" }, .Parent { "/verse.org/A/class_in_A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/B/class_in_B" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { UE::Core::FStrongVersePath("/verse.org/A") } },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A/myB" }, .Target { "/verse.org/A" }, .bCanRead = true },
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A/myB" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/class_in_A/myB" }, .bCanRead = false },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/A/class_in_A/myB" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A/myB" }, .Target { "/verse.org/A/class_in_A/myB" }, .bCanRead = true },
				{ .Context { "/verse.org/B" }, .Target { "/verse.org/B" }, .bCanRead = true },
				{ .Context { "/verse.org/B/class_in_B" }, .Target { "/verse.org/B" }, .bCanRead = true },
				{ .Context { "/verse.org/B" }, .Target { "/verse.org/B/class_in_B" }, .bCanRead = true },
				{ .Context { "/verse.org/B/class_in_B" }, .Target { "/verse.org/B/class_in_B" }, .bCanRead = true },
				{ .Context { "/verse.org/B/class_in_B" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/B/class_in_B" }, .bCanRead = true }, // Only true because of scoping
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					A<public> := module:
						class_in_A<public> := class:
							myB<private>:B.class_in_B = B.class_in_B{}
					B<public> := module:
						class_in_B := class:
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/A" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/A/class_in_A" }, .Parent { "/verse.org/A" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/A/class_in_A/myB" }, .Parent { "/verse.org/A/class_in_A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{ .Path { "/verse.org/B" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/B/class_in_B" }, .Parent { "/verse.org/B" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A/myB" }, .Target { "/verse.org/A" }, .bCanRead = true },
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A/myB" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A" }, .Target { "/verse.org/A/class_in_A/myB" }, .bCanRead = false },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/A/class_in_A/myB" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A/myB" }, .Target { "/verse.org/A/class_in_A/myB" }, .bCanRead = true },
				{ .Context { "/verse.org/B" }, .Target { "/verse.org/B" }, .bCanRead = true },
				{ .Context { "/verse.org/B/class_in_B" }, .Target { "/verse.org/B" }, .bCanRead = true },
				{ .Context { "/verse.org/B" }, .Target { "/verse.org/B/class_in_B" }, .bCanRead = true },
				{ .Context { "/verse.org/B/class_in_B" }, .Target { "/verse.org/B/class_in_B" }, .bCanRead = true },
				{ .Context { "/verse.org/B/class_in_B" }, .Target { "/verse.org/A/class_in_A" }, .bCanRead = true },
				{ .Context { "/verse.org/A/class_in_A" }, .Target { "/verse.org/B/class_in_B" }, .bCanRead = false }, // Now false as class_in_b is internal
			}
		},
		// var tests
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<public> IntArray<public>:[]int = array{1,2,3}
						foo():void =
							X := A { }
							set X.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/foo" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = true },
			}
		},
		{
			.RegisteredPaths =
			{
				// Pretty sure the error verse provides is somewhat confused but really it's complaining about the write access being insufficient
				/*
					Module<public> := module:
						A<public> := class:
							var<private> IntArray<public>:[]int = array{1,2,3}
						foo():void =
							X := A { }
							set X.IntArray = array{1,2,3} # V3509: This assignment expects a value of type false, but the assigned value is an incompatible value of type []type{_X:int where 1 <= _X, _X <= 3}.
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Private, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/foo" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<public> IntArray<private>:[]int = array{1,2,3}  
						foo():void =
							X := A { }
							set X.IntArray = array{1,2,3} # V3593: Invalid access of private data 
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/foo" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				// Invalid (Won't compile / Registry Asserts). Write cannot be more visible than Read
				//{ .Context { "/verse.org/Module/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = false, .bCanWrite = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<public> IntArray<internal>:[]int = array{1,2,3}
						foo():void =
							X := A { }
							set X.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/foo" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<public> IntArray<private>:[]int = array{1,2,3}
							foo():void =
								set A{}.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/A/foo" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/A/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<protected> IntArray<internal>:[]int = array{1,2,3}
						foo():void =
							set A{}.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Protected, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/foo" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<protected> IntArray<internal>:[]int = array{1,2,3}
							foo():void =
								set A{}.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Protected, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/A/foo" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/A/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					Module<public> := module:
						A<public> := class:
							var<protected> IntArray<internal>:[]int = array{1,2,3}
						B<public> := class(A):
							foo():void =
								set A{}.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Module" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/Module/A/IntArray" }, .Parent { "/verse.org/Module/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Protected, .Flags = EFlags::Var },
				{ .Path { "/verse.org/Module/B" }, .Parent { "/verse.org/Module" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper { "/verse.org/Module/A" } },
				{ .Path { "/verse.org/Module/B/foo" }, .Parent { "/verse.org/Module/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/Module/B/foo" }, .Target { "/verse.org/Module/A/IntArray" }, .bCanRead = true, .bCanWrite = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					ModuleA<public> := module:
						A<public> := class:
							var<internal> IntArray<public>:[]int = array{1,2,3}
					ModuleB<public> := module:
						foo():void =
							set ModuleA.A{}.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/ModuleA" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/ModuleA/A" }, .Parent { "/verse.org/ModuleA" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/ModuleA/A/IntArray" }, .Parent { "/verse.org/ModuleA/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Internal, .Flags = EFlags::Var },
				{ .Path { "/verse.org/ModuleB" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/ModuleB/foo" }, .Parent { "/verse.org/ModuleB" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/ModuleB/foo" }, .Target { "/verse.org/ModuleA/A/IntArray" }, .bCanRead = true, .bCanWrite = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					ModuleA<public> := module:
						A<public> := class:
							var<public> IntArray<internal>:[]int = array{1,2,3} # Invalid. Write cannot be more visible than Read
					ModuleB<public> := module:
						foo():void =
							set ModuleA.A{}.IntArray = array{1,2,3}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/ModuleA" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/ModuleA/A" }, .Parent { "/verse.org/ModuleA" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/ModuleA/A/IntArray" }, .Parent { "/verse.org/ModuleA/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{ .Path { "/verse.org/ModuleB" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/ModuleB/foo" }, .Parent { "/verse.org/ModuleB" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				// Invalid (Won't compile / Registry Asserts). Write cannot be more visible than Read
				//{ .Context { "/verse.org/ModuleB/foo" }, .Target { "/verse.org/ModuleA/A/IntArray" }, .bCanRead = false, .bCanWrite = false },
			}
		},
		// constructability
		{
			.RegisteredPaths =
			{
				/*
					X := module:
						A<public> := class<public>:
							myMember<internal>:int=0
					Y := module:
						B := class:
							myFunction(a:X.A):void=
								X.A{}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Public },
				{ .Path { "/verse.org/X/A/myMember" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B/myFunction" }, .Parent { "/verse.org/Y/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true },
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/Y/B" }, .bCanConstruct = false }, // Normal accessibility rules 
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/Y" }, .bCanConstruct = false }, // Nonsensical
				{ .Context { "/verse.org/X/A/myMember" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true }, // Nonsensical. True because they share the same scope. Should we error users who give bad input?
				{ .Context { "/verse.org/Y/B" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true },
				{ .Context { "/verse.org/Y/B/myFunction" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					X := module:
						A<public> := class<internal>:
							myMember<internal>:int=0
					Y := module:
						B := class:
							myFunction(a:X.A):void=
								X.A{}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A/myMember" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B/myFunction" }, .Parent { "/verse.org/Y/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true },
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/Y/B" }, .bCanConstruct = false }, // Normal accessibility rules 
				{ .Context { "/verse.org/Y/B" }, .Target { "/verse.org/X/A" }, .bCanConstruct = false },
				{ .Context { "/verse.org/Y/B/myFunction" }, .Target { "/verse.org/X/A" }, .bCanConstruct = false },
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					X := module:
						A<public> := class<scoped{Y}>:
							myMember<internal>:int=0
					Y := module:
						B := class:
							myFunction(a:X.A):void=
								X.A{}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Scoped, .ConstructorScopeAccessPaths { UE::Core::FStrongVersePath("/verse.org/Y") }},
				{ .Path { "/verse.org/X/A/myMember" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B/myFunction" }, .Parent { "/verse.org/Y/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true },
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/Y/B" }, .bCanConstruct = false }, // Normal accessibility rules 
				{ .Context { "/verse.org/Y/B" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true }, // Scoped
				{ .Context { "/verse.org/Y/B/myFunction" }, .Target { "/verse.org/X/A" }, .bCanConstruct = true }, // Scoped
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					X := module:
						A<public> := class<abstract>:
						myFunction():void=
							A{}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Flags = EFlags::Abstract },
				{ .Path { "/verse.org/X/myFunction" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },

			},
			.Tests =
			{
				{ .Context { "/verse.org/X/myFunction" }, .Target { "/verse.org/X/A" }, .bCanConstruct = false }, // Abstract
			}
		},
	};

	// Test cases
	{
		for (FAccessibilityTestCase& TestCase : TestCases)
		{
			FVersePathRegistry Registry;

			// Populate registry
			FRegistryBuilder RegistryBuilder(TEXT("AccessibilityTestPackage"));
			for (const FRegistryBuilder::FPathDesc& PathDesc : TestCase.RegisteredPaths)
			{
				check(RegistryBuilder.RegisterPath(PathDesc));
			}

			Registry.RegisterPackagePaths(RegistryBuilder);

			// Run Tests
			for (const FAccessibilityTestCase::FTest& Test : TestCase.Tests)
			{
				if (Test.bCanWrite.IsSet())
				{
					bool bActualResult = Registry.CanWrite(Test.Context, Test.Target);
					TestTrue(FString::Printf(TEXT("%hs %hs be writable from %hs"), *Test.Target.ToString(), (*Test.bCanWrite ? "should" : "should not"), *Test.Context.ToString()), bActualResult == *Test.bCanWrite);
				}
				if (Test.bCanRead.IsSet())
				{
					bool bActualResult = Registry.CanRead(Test.Context, Test.Target);
					TestTrue(FString::Printf(TEXT("%hs %hs be readable from %hs"), *Test.Target.ToString(), (*Test.bCanRead ? "should" : "should not"), *Test.Context.ToString()), bActualResult == *Test.bCanRead);
				}
				if (Test.bCanConstruct.IsSet())
				{
					bool bActualResult = Registry.CanConstruct(Test.Context, Test.Target);
					TestTrue(FString::Printf(TEXT("%hs %hs be constructable from %hs"), *Test.Target.ToString(), (*Test.bCanConstruct ? "should" : "should not"), *Test.Context.ToString()), bActualResult == *Test.bCanConstruct);
				}
			}
		}
	}
}


void FVersePathRegistryTestsBase::RunDerivedDataParityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	FVersePathRegistry Registry;

	auto Add = [](FRegistryBuilder& Builder, const TCHAR* Path, const TCHAR* Parent, EPathKind Kind, FStrongVersePath Super = {})
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (Parent) { Desc.Parent = FStrongVersePath(Parent); }
		Desc.Kind = Kind;
		Desc.ReadAccess = EAccess::Internal;
		if (Super.IsValidHandle()) { Desc.ClassSuper = Super; }
		TestTrue(TEXT("parity path registers"), Builder.RegisterPath(Desc));
	};

	// A varied hierarchy: nested modules, a class with data/function members, an interface with a member
	// (exercises "scope walk stops at Interface"), a subclass with a super, and data directly under a module
	// (exercises "no enclosing class/interface -> Null").
	auto PopulateVariedPaths = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, TEXT("/verse.org"), nullptr, EPathKind::Module);
		Add(Builder, TEXT("/verse.org/M"), TEXT("/verse.org"), EPathKind::Module);
		Add(Builder, TEXT("/verse.org/M/N"), TEXT("/verse.org/M"), EPathKind::Module);
		Add(Builder, TEXT("/verse.org/M/N/Base"), TEXT("/verse.org/M/N"), EPathKind::Class);
		Add(Builder, TEXT("/verse.org/M/N/Base/field"), TEXT("/verse.org/M/N/Base"), EPathKind::Data);
		Add(Builder, TEXT("/verse.org/M/N/Base/fn"), TEXT("/verse.org/M/N/Base"), EPathKind::Function);
		Add(Builder, TEXT("/verse.org/M/N/Iface"), TEXT("/verse.org/M/N"), EPathKind::Interface);
		Add(Builder, TEXT("/verse.org/M/N/Iface/imethod"), TEXT("/verse.org/M/N/Iface"), EPathKind::Function);
		Add(Builder, TEXT("/verse.org/M/N/Sub"), TEXT("/verse.org/M/N"), EPathKind::Class, FStrongVersePath(TEXT("/verse.org/M/N/Base")));
		Add(Builder, TEXT("/verse.org/M/topData"), TEXT("/verse.org/M"), EPathKind::Data);
	};

	auto CheckParity = [](FVersePathRegistry& Reg)
	{
		// Guard against a silently-empty registry making the parity loop vacuous.
		TestTrue(TEXT("registry is non-empty"), Reg.Num() > 0);

		// For every live index, the baked lookups must equal the raw parent-chain walks.
		for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : Reg.PathToPathDataIndex)
		{
			const uint32 Index = Pair.Value;
			TestEqual(TEXT("baked module index matches raw walk"),
				Reg.GetModuleNoLock(Index), Reg.GetModuleRawNoLock(Index));
			TestEqual(TEXT("baked scope class/interface index matches raw walk"),
				Reg.GetScopeClassOrInterfaceNoLock(Index), Reg.GetScopeClassOrInterfaceRawNoLock(Index));
		}
	};

	// Initial registration.
	FRegistryBuilder Builder(TEXT("ParityPackage"));
	PopulateVariedPaths(Builder);
	Registry.RegisterPackagePaths(Builder);
	CheckParity(Registry);

	// Unregister frees every slot, then a second package re-registers the same hierarchy so its paths
	// reuse the recycled FreeList indices. The bake must still produce indices identical to the raw walk.
	Registry.UnregisterPackagePaths(TEXT("ParityPackage"));
	FRegistryBuilder Builder2(TEXT("ParityPackage2"));
	PopulateVariedPaths(Builder2);
	Registry.RegisterPackagePaths(Builder2);
	CheckParity(Registry);

	// -----------------------------------------------------------------------------------------------------------------
	// Incremental-bake affected-set coverage.
	//
	// Each of the following re-registers (of the same package, so they reconcile rather than rebuild) exercises a
	// distinct affected-set path through the incremental bake, and after each one the baked arrays must still equal the
	// raw walks for every live index. These cases are the correctness gate for making BakeDerivedData incremental:
	//   (b) add a child under an existing class  -> AddedHandles non-empty (bake the added node's subtree).
	//   (c) change a path's kind                 -> UpdatedHandles (re-bake the subtree: an unchanged descendant's baked
	//                                               module/scope changes because its ancestor's kind changed).
	//   (d) change a path's parent (move subtree)-> UpdatedHandles (moved node) + AddedHandles (new parent): descendants'
	//                                               baked module changes even though they are themselves unchanged.
	//   (e) cull a subtree                       -> RemovedHandlesToPath non-empty (culled indices baked to Null).
	//
	// A fresh registry per case keeps each affected-set in isolation so a parity failure points at exactly one path.

	// Base hierarchy shared by (b)-(e): nested modules, a class C with data+function members (the subtree we mutate),
	// an interface with a member, and data directly under a module.
	auto PopulateBase = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, TEXT("/e"), nullptr, EPathKind::Module);
		Add(Builder, TEXT("/e/A"), TEXT("/e"), EPathKind::Module);
		Add(Builder, TEXT("/e/A/B"), TEXT("/e/A"), EPathKind::Module);
		Add(Builder, TEXT("/e/A/B/C"), TEXT("/e/A/B"), EPathKind::Class);
		Add(Builder, TEXT("/e/A/B/C/d"), TEXT("/e/A/B/C"), EPathKind::Data);
		Add(Builder, TEXT("/e/A/B/C/f"), TEXT("/e/A/B/C"), EPathKind::Function);
		Add(Builder, TEXT("/e/A/B/I"), TEXT("/e/A/B"), EPathKind::Interface);
		Add(Builder, TEXT("/e/A/B/I/m"), TEXT("/e/A/B/I"), EPathKind::Function);
		Add(Builder, TEXT("/e/A/other"), TEXT("/e/A"), EPathKind::Data);
	};

	// (b) Re-register the base plus one new data child under the existing class C.
	{
		FVersePathRegistry Reg;
		FRegistryBuilder B0(TEXT("Evolve"));
		PopulateBase(B0);
		Reg.RegisterPackagePaths(B0);
		CheckParity(Reg);

		FRegistryBuilder B1(TEXT("Evolve"));
		PopulateBase(B1);
		Add(B1, TEXT("/e/A/B/C/d2"), TEXT("/e/A/B/C"), EPathKind::Data);
		Reg.RegisterPackagePaths(B1);
		CheckParity(Reg);
	}

	// (c) Re-register with class C flipped to a Module, keeping its children. The children (d, f) are themselves
	// unchanged, but their baked module (and scope class/interface) change because C's kind changed -- so the whole
	// subtree of the updated node must be re-baked, not just the node itself.
	{
		FVersePathRegistry Reg;
		FRegistryBuilder B0(TEXT("Evolve"));
		PopulateBase(B0);
		Reg.RegisterPackagePaths(B0);
		CheckParity(Reg);

		FRegistryBuilder B1(TEXT("Evolve"));
		Add(B1, TEXT("/e"), nullptr, EPathKind::Module);
		Add(B1, TEXT("/e/A"), TEXT("/e"), EPathKind::Module);
		Add(B1, TEXT("/e/A/B"), TEXT("/e/A"), EPathKind::Module);
		Add(B1, TEXT("/e/A/B/C"), TEXT("/e/A/B"), EPathKind::Module); // Class -> Module
		Add(B1, TEXT("/e/A/B/C/d"), TEXT("/e/A/B/C"), EPathKind::Data);
		Add(B1, TEXT("/e/A/B/C/f"), TEXT("/e/A/B/C"), EPathKind::Function);
		Add(B1, TEXT("/e/A/B/I"), TEXT("/e/A/B"), EPathKind::Interface);
		Add(B1, TEXT("/e/A/B/I/m"), TEXT("/e/A/B/I"), EPathKind::Function);
		Add(B1, TEXT("/e/A/other"), TEXT("/e/A"), EPathKind::Data);
		Reg.RegisterPackagePaths(B1);
		CheckParity(Reg);
	}

	// (d) Re-register moving class C (with its children) from under /e/A/B to a brand-new module /e/A/D. C is updated
	// (parent changed) and D is added: C's descendants (d, f) are unchanged yet their baked module moves from B to D.
	{
		FVersePathRegistry Reg;
		FRegistryBuilder B0(TEXT("Evolve"));
		PopulateBase(B0);
		Reg.RegisterPackagePaths(B0);
		CheckParity(Reg);

		FRegistryBuilder B1(TEXT("Evolve"));
		Add(B1, TEXT("/e"), nullptr, EPathKind::Module);
		Add(B1, TEXT("/e/A"), TEXT("/e"), EPathKind::Module);
		Add(B1, TEXT("/e/A/B"), TEXT("/e/A"), EPathKind::Module);
		Add(B1, TEXT("/e/A/D"), TEXT("/e/A"), EPathKind::Module);      // new parent
		Add(B1, TEXT("/e/A/B/C"), TEXT("/e/A/D"), EPathKind::Class);   // C moved under D
		Add(B1, TEXT("/e/A/B/C/d"), TEXT("/e/A/B/C"), EPathKind::Data);
		Add(B1, TEXT("/e/A/B/C/f"), TEXT("/e/A/B/C"), EPathKind::Function);
		Add(B1, TEXT("/e/A/B/I"), TEXT("/e/A/B"), EPathKind::Interface);
		Add(B1, TEXT("/e/A/B/I/m"), TEXT("/e/A/B/I"), EPathKind::Function);
		Add(B1, TEXT("/e/A/other"), TEXT("/e/A"), EPathKind::Data);
		Reg.RegisterPackagePaths(B1);
		CheckParity(Reg);
	}

	// (e) Re-register omitting the whole class-C subtree (C, d, f are culled). The culled indices must be baked to Null
	// and every surviving live index must still match its raw walk.
	{
		FVersePathRegistry Reg;
		FRegistryBuilder B0(TEXT("Evolve"));
		PopulateBase(B0);
		Reg.RegisterPackagePaths(B0);
		CheckParity(Reg);

		FRegistryBuilder B1(TEXT("Evolve"));
		Add(B1, TEXT("/e"), nullptr, EPathKind::Module);
		Add(B1, TEXT("/e/A"), TEXT("/e"), EPathKind::Module);
		Add(B1, TEXT("/e/A/B"), TEXT("/e/A"), EPathKind::Module);
		Add(B1, TEXT("/e/A/B/I"), TEXT("/e/A/B"), EPathKind::Interface);
		Add(B1, TEXT("/e/A/B/I/m"), TEXT("/e/A/B/I"), EPathKind::Function);
		Add(B1, TEXT("/e/A/other"), TEXT("/e/A"), EPathKind::Data);
		Reg.RegisterPackagePaths(B1);
		CheckParity(Reg);
	}

	// (f) Reference-counted-module orphan survivor. This is the one path through a cull that mutates a survivor that is
	// neither added nor updated: a shared module can outlive a freed ancestor. It is why a cull must take the full bake.
	//   - P1 registers modules /A and /A/B.
	//   - P2 registers /A/B (as a module, parent /A) plus a class /A/B/C under it. Now /A is referenced only by {P1} while
	//     /A/B is referenced by {P1, P2}.
	//   - Re-registering P1 as an empty builder culls P1's contributions: /A loses its last referencer and is removed, but
	//     /A/B survives (P2 still references it) with its parent handle now pointing at the freed /A slot.
	// The crux: parity (baked == raw) must still hold for every live index -- in particular the orphaned survivor /A/B,
	// whose scope-class/interface raw walk steps onto the freed /A -- and access checks on the survivor must still work.
	// In practice this can't happen due to how compilation works, however we should ensure the registry is resilient 
	// to this case out of caution.
	{
		FVersePathRegistry Reg;

		FRegistryBuilder P1(TEXT("OrphanP1"));
		Add(P1, TEXT("/A"), nullptr, EPathKind::Module);
		Add(P1, TEXT("/A/B"), TEXT("/A"), EPathKind::Module);
		Reg.RegisterPackagePaths(P1);
		CheckParity(Reg);

		FRegistryBuilder P2(TEXT("OrphanP2"));
		Add(P2, TEXT("/A/B"), TEXT("/A"), EPathKind::Module);
		{
			// A constructable public class under /A/B so CanRead/CanConstruct have something meaningful to resolve.
			FRegistryBuilder::FPathDesc Desc;
			Desc.Path = FStrongVersePath(TEXT("/A/B/C"));
			Desc.Parent = FStrongVersePath(TEXT("/A/B"));
			Desc.Kind = EPathKind::Class;
			Desc.ReadAccess = EAccess::Public;
			Desc.ConstructorAccess = EAccess::Public;
			TestTrue(TEXT("orphan class registers"), P2.RegisterPath(Desc));
		}
		Reg.RegisterPackagePaths(P2);
		CheckParity(Reg);

		const FPathHandle H_AB = Reg.FindPath(FStrongVersePath(TEXT("/A/B")));
		const FPathHandle H_C = Reg.FindPath(FStrongVersePath(TEXT("/A/B/C")));
		TestFalse(TEXT("/A/B registered"), H_AB.IsNull());
		TestFalse(TEXT("/A/B/C registered"), H_C.IsNull());

		// Re-register P1 empty -> culls /A (last referencer) and recurses; /A/B survives via P2's reference.
		FRegistryBuilder P1Empty(TEXT("OrphanP1"));
		Reg.RegisterPackagePaths(P1Empty);

		// /A is gone; /A/B and /A/B/C survive as an orphaned subtree whose top module's parent handle is now freed.
		TestTrue(TEXT("/A culled (last referencer removed)"), Reg.FindPath(FStrongVersePath(TEXT("/A"))).IsNull());
		TestFalse(TEXT("/A/B survives the cull"), Reg.FindPath(FStrongVersePath(TEXT("/A/B"))).IsNull());
		TestFalse(TEXT("/A/B/C survives the cull"), Reg.FindPath(FStrongVersePath(TEXT("/A/B/C"))).IsNull());

		// The crux assertion: baked == raw for every live index after the orphan-producing cull.
		CheckParity(Reg);

		// Access checks on the orphaned survivor still resolve correctly.
		TestTrue(TEXT("orphan module can read its own public class"),
			Reg.CanRead(FStrongVersePath(TEXT("/A/B")), FStrongVersePath(TEXT("/A/B/C"))));
		TestTrue(TEXT("orphan module can construct its own public class"),
			Reg.CanConstruct(FStrongVersePath(TEXT("/A/B")), FStrongVersePath(TEXT("/A/B/C"))));
	}
}


void FVersePathRegistryTestsBase::RunScopedAncestorParityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Flexible adder: lets a path declare Scoped in Read and/or Constructor access, with the matching scope lists, so the
	// test can exercise the "any scoped access type" coarseness of the baked flag (Read-scoped and Ctor-scoped ancestors).
	auto Add = [](FRegistryBuilder& Builder, const TCHAR* Path, const TCHAR* Parent, EPathKind Kind,
		EAccess Read = EAccess::Internal, EAccess Ctor = EAccess::Internal,
		TArray<FStrongVersePath> ReadScopes = {}, TArray<FStrongVersePath> CtorScopes = {},
		EAccess Write = EAccess::Private)
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (Parent) { Desc.Parent = FStrongVersePath(Parent); }
		Desc.Kind = Kind;
		Desc.ReadAccess = Read;
		Desc.WriteAccess = Write;
		Desc.ConstructorAccess = Ctor;
		Desc.ReadScopeAccessPaths = MoveTemp(ReadScopes);
		Desc.ConstructorScopeAccessPaths = MoveTemp(CtorScopes);
		TestTrue(TEXT("scoped-ancestor parity path registers"), Builder.RegisterPath(Desc));
	};

	// Verifies, for every live index, that the baked BakedHasScopedAncestor flag equals the raw strict-ancestor walk, and
	// that the raw walk itself equals an independant ancestor-set oracle (collect strict ancestors first, then test the
	// predicate -- structurally distinct from the raw early-return walk). Also asserts the flag is non-vacuous both ways.
	auto CheckScopedAncestorParity = [this](FVersePathRegistry& Reg)
	{
		TestTrue(TEXT("scoped-ancestor registry is non-empty"), Reg.Num() > 0);

		auto OracleHasScopedAncestor = [&Reg](uint32 Index)
		{
			// Collect the full strict-ancestor set (bounded by handle validity, matching the production walk), then test.
			TArray<uint32> Ancestors;
			TSet<uint32> Seen;
			FPathHandle H = Reg.PathDatas[Index].Parent;
			while (Reg.IsValidHandleNoLock(H) && !Seen.Contains(H.Index))
			{
				Seen.Add(H.Index);
				Ancestors.Add(H.Index);
				H = Reg.PathDatas[H.Index].Parent;
			}
			for (const uint32 A : Ancestors)
			{
				const FPathData& D = Reg.PathDatas[A];
				if (D.ReadAccess == EAccess::Scoped || D.WriteAccess == EAccess::Scoped || D.ConstructorAccess == EAccess::Scoped)
				{
					return true;
				}
			}
			return false;
		};

		bool bAnyTrue = false;
		bool bAnyFalse = false;
		for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : Reg.PathToPathDataIndex)
		{
			const uint32 Index = Pair.Value;
			const bool bRaw = Reg.HasScopedAncestorRawNoLock(Index);
			TestTrue(TEXT("raw scoped-ancestor flag matches independent oracle"), bRaw == OracleHasScopedAncestor(Index));
			TestTrue(TEXT("baked scoped-ancestor flag matches raw walk"), Reg.BakedHasScopedAncestor[Index] == bRaw);
			bAnyTrue |= bRaw;
			bAnyFalse |= !bRaw;
		}
		// Guard against a degenerate forest making either side of the flag vacuous.
		TestTrue(TEXT("some live node has a scoped ancestor"), bAnyTrue);
		TestTrue(TEXT("some live node has no scoped ancestor"), bAnyFalse);
	};

	// Base forest. Depths and access types are varied: a Read-scoped class with internal descendants, a Ctor-scoped class
	// with internal descendants (exercises the "any access type" coarseness), branches with NO scoped node at all, and a
	// dedicated reference-site module /g/Ref that the scoped grants name.
	auto PopulateBase = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, TEXT("/g"), nullptr, EPathKind::Module);
		Add(Builder, TEXT("/g/Ref"), TEXT("/g"), EPathKind::Module);
		Add(Builder, TEXT("/g/Ref/fn"), TEXT("/g/Ref"), EPathKind::Function);
		// A branch with no scoped node anywhere (every node's flag must be false).
		Add(Builder, TEXT("/g/NoScope"), TEXT("/g"), EPathKind::Module);
		Add(Builder, TEXT("/g/NoScope/A"), TEXT("/g/NoScope"), EPathKind::Class);
		Add(Builder, TEXT("/g/NoScope/A/m"), TEXT("/g/NoScope/A"), EPathKind::Data);
		// Read-scoped class deep under internal modules; its descendants have a scoped ancestor, it itself does not.
		Add(Builder, TEXT("/g/Deep"), TEXT("/g"), EPathKind::Module);
		Add(Builder, TEXT("/g/Deep/S"), TEXT("/g/Deep"), EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath(TEXT("/g/Ref")) });
		Add(Builder, TEXT("/g/Deep/S/d"), TEXT("/g/Deep/S"), EPathKind::Data);
		Add(Builder, TEXT("/g/Deep/S/g2"), TEXT("/g/Deep/S"), EPathKind::Function);
		// Constructor-scoped class; its descendants have a scoped ancestor via a NON-Read access type.
		Add(Builder, TEXT("/g/Ctor"), TEXT("/g"), EPathKind::Module);
		Add(Builder, TEXT("/g/Ctor/K"), TEXT("/g/Ctor"), EPathKind::Class, EAccess::Public, EAccess::Scoped,
			{}, { FStrongVersePath(TEXT("/g/Ref")) });
		Add(Builder, TEXT("/g/Ctor/K/inner"), TEXT("/g/Ctor/K"), EPathKind::Class, EAccess::Public);
		Add(Builder, TEXT("/g/Ctor/K/inner/x"), TEXT("/g/Ctor/K/inner"), EPathKind::Data);
		// Write-scoped class; its descendant has a scoped ancestor via the WRITE access type (exercises the Write branch of
		// the scoped-ancestor flag/oracle). ReadAccess=Public keeps write no more visible than read.
		Add(Builder, TEXT("/g/Write"), TEXT("/g"), EPathKind::Module);
		Add(Builder, TEXT("/g/Write/W"), TEXT("/g/Write"), EPathKind::Class, EAccess::Public, EAccess::Internal,
			{}, {}, EAccess::Scoped);
		Add(Builder, TEXT("/g/Write/W/w"), TEXT("/g/Write/W"), EPathKind::Data);
		// Another no-scope branch (kept across mutations so bAnyFalse stays satisfied).
		Add(Builder, TEXT("/g/Plain"), TEXT("/g"), EPathKind::Module);
		Add(Builder, TEXT("/g/Plain/P"), TEXT("/g/Plain"), EPathKind::Class);
		Add(Builder, TEXT("/g/Plain/P/q"), TEXT("/g/Plain/P"), EPathKind::Data);
	};

	// Initial registration.
	FVersePathRegistry Registry;
	FRegistryBuilder Builder(TEXT("ScopedAncestorPkg"));
	PopulateBase(Builder);
	Registry.RegisterPackagePaths(Builder);
	CheckScopedAncestorParity(Registry);

	// Confirm the write access type drives the scoped-ancestor flag: w's only scoped strict ancestor (W) is scoped via
	// WriteAccess alone, so this would be false if the flag/oracle ignored the Write access type.
	TestTrue(TEXT("w has a scoped ancestor via the Write access type"),
		Registry.HasScopedAncestorRawNoLock(Registry.FindPath(FStrongVersePath(TEXT("/g/Write/W/w"))).Index));

	// Functional controls proving the gate does not change results. These hold identically with and without the gate.
	// (1) Far-internal deny: target has no scoped ancestor - the gate skips the ancestor loop -> still denied.
	TestFalse(TEXT("far-internal read with no scoped ancestor is denied"),
		Registry.CanRead(FStrongVersePath(TEXT("/g/Ref")), FStrongVersePath(TEXT("/g/NoScope/A/m"))));
	// (2) Scoped-miss deny: target S is Scoped but the context is not in its scope and not same-module - no scoped ancestor
	//     above S -> gate skips loop -> still denied.
	TestFalse(TEXT("scoped-miss read is denied"),
		Registry.CanRead(FStrongVersePath(TEXT("/g/NoScope")), FStrongVersePath(TEXT("/g/Deep/S"))));
	// (3) Inherited-scope grant (Read): internal data d under Read-scoped ancestor S that grants /g/Ref -> granted.
	TestTrue(TEXT("inherited read scope grants far-internal data"),
		Registry.CanRead(FStrongVersePath(TEXT("/g/Ref")), FStrongVersePath(TEXT("/g/Deep/S/d"))));
	// (4) Inherited-scope grant (Constructor): internal class inner under Ctor-scoped ancestor K that grants /g/Ref.
	TestTrue(TEXT("inherited constructor scope grants far-internal class"),
		Registry.CanConstruct(FStrongVersePath(TEXT("/g/Ref")), FStrongVersePath(TEXT("/g/Ctor/K/inner"))));

	// Mutation (add): add a new internal data child under the Read-scoped class S -> it must gain a scoped ancestor.
	{
		FRegistryBuilder B(TEXT("ScopedAncestorPkg"));
		PopulateBase(B);
		Add(B, TEXT("/g/Deep/S/d2"), TEXT("/g/Deep/S"), EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckScopedAncestorParity(Registry);
	}

	// Mutation (update, scope-level change on): flip /g/Plain/P from Internal to Read-scoped. Its unchanged descendant q
	// must gain a scoped ancestor even though q itself was not edited -> the updated node's whole subtree must be re-baked.
	{
		FRegistryBuilder B(TEXT("ScopedAncestorPkg"));
		PopulateBase(B);
		// Overwrite /g/Plain/P in place with a scoped read access + scope list.
		Add(B, TEXT("/g/Plain/P"), TEXT("/g/Plain"), EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath(TEXT("/g/Ref")) });
		Registry.RegisterPackagePaths(B);
		CheckScopedAncestorParity(Registry);
		TestTrue(TEXT("q gained a scoped ancestor after P became scoped"),
			Registry.HasScopedAncestorRawNoLock(Registry.FindPath(FStrongVersePath(TEXT("/g/Plain/P/q"))).Index));
	}

	// Mutation (update, scope-level change off): flip /g/Deep/S back from Scoped to Internal. Its descendants d, g2, d2
	// must lose their scoped ancestor. (We must re-add P as scoped here too so it is unchanged vs the prior state.)
	{
		FRegistryBuilder B(TEXT("ScopedAncestorPkg"));
		PopulateBase(B);
		Add(B, TEXT("/g/Deep/S"), TEXT("/g/Deep"), EPathKind::Class, EAccess::Internal); // Scoped -> Internal
		Add(B, TEXT("/g/Deep/S/d2"), TEXT("/g/Deep/S"), EPathKind::Data);
		Add(B, TEXT("/g/Plain/P"), TEXT("/g/Plain"), EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath(TEXT("/g/Ref")) });
		Registry.RegisterPackagePaths(B);
		CheckScopedAncestorParity(Registry);
		TestFalse(TEXT("d lost its scoped ancestor after S became internal"),
			Registry.HasScopedAncestorRawNoLock(Registry.FindPath(FStrongVersePath(TEXT("/g/Deep/S/d"))).Index));
	}

	// Mutation (reparent): move the NoScope class A (and its data m) to live under the Ctor-scoped class K. A and m must
	// gain a scoped ancestor (K) even though A/m themselves are structurally the same nodes, just re-parented.
	{
		FRegistryBuilder B(TEXT("ScopedAncestorPkg"));
		Add(B, TEXT("/g"), nullptr, EPathKind::Module);
		Add(B, TEXT("/g/Ref"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Ref/fn"), TEXT("/g/Ref"), EPathKind::Function);
		Add(B, TEXT("/g/NoScope"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Deep"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Deep/S"), TEXT("/g/Deep"), EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath(TEXT("/g/Ref")) });
		Add(B, TEXT("/g/Deep/S/d"), TEXT("/g/Deep/S"), EPathKind::Data);
		Add(B, TEXT("/g/Deep/S/g2"), TEXT("/g/Deep/S"), EPathKind::Function);
		Add(B, TEXT("/g/Ctor"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Ctor/K"), TEXT("/g/Ctor"), EPathKind::Class, EAccess::Public, EAccess::Scoped,
			{}, { FStrongVersePath(TEXT("/g/Ref")) });
		Add(B, TEXT("/g/Ctor/K/inner"), TEXT("/g/Ctor/K"), EPathKind::Class, EAccess::Public);
		Add(B, TEXT("/g/Ctor/K/inner/x"), TEXT("/g/Ctor/K/inner"), EPathKind::Data);
		// A (+ m) moved under the Ctor-scoped K.
		Add(B, TEXT("/g/Ctor/K/A"), TEXT("/g/Ctor/K"), EPathKind::Class);
		Add(B, TEXT("/g/Ctor/K/A/m"), TEXT("/g/Ctor/K/A"), EPathKind::Data);
		Add(B, TEXT("/g/Plain"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Plain/P"), TEXT("/g/Plain"), EPathKind::Class);
		Add(B, TEXT("/g/Plain/P/q"), TEXT("/g/Plain/P"), EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckScopedAncestorParity(Registry);
		TestTrue(TEXT("reparented A/m gained a scoped ancestor under K"), Registry.HasScopedAncestorRawNoLock(Registry.FindPath(FStrongVersePath(TEXT("/g/Ctor/K/A/m"))).Index));
	}

	// Mutation (cull): re-register omitting the whole /g/Ctor subtree (K, inner, x, and the reparented A/m) -> those
	// indices are freed and their baked flags cleared; surviving live indices must still match the raw walk.
	{
		FRegistryBuilder B(TEXT("ScopedAncestorPkg"));
		Add(B, TEXT("/g"), nullptr, EPathKind::Module);
		Add(B, TEXT("/g/Ref"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Ref/fn"), TEXT("/g/Ref"), EPathKind::Function);
		Add(B, TEXT("/g/Deep"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Deep/S"), TEXT("/g/Deep"), EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath(TEXT("/g/Ref")) });
		Add(B, TEXT("/g/Deep/S/d"), TEXT("/g/Deep/S"), EPathKind::Data);
		// Keep a no-scope branch so the "some node has no scoped ancestor" guard stays satisfied.
		Add(B, TEXT("/g/Plain"), TEXT("/g"), EPathKind::Module);
		Add(B, TEXT("/g/Plain/P"), TEXT("/g/Plain"), EPathKind::Class);
		Add(B, TEXT("/g/Plain/P/q"), TEXT("/g/Plain/P"), EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckScopedAncestorParity(Registry);
		TestTrue(TEXT("/g/Ctor culled"), Registry.FindPath(FStrongVersePath(TEXT("/g/Ctor"))).IsNull());
	}

	// Mutation (unregister + re-register): free every slot then rebuild so the recycled FreeList indices are re-baked.
	{
		Registry.UnregisterPackagePaths(TEXT("ScopedAncestorPkg"));
		FRegistryBuilder B(TEXT("ScopedAncestorPkg2"));
		PopulateBase(B);
		Registry.RegisterPackagePaths(B);
		CheckScopedAncestorParity(Registry);
	}
}


void FVersePathRegistryTestsBase::RunSharedPathAcrossBuildersTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;
	using EAccess = EVerseAccessLevel;

	// Regression: a non-module path shared by several packages (a class under a shared module -- mirrors a builtin
	// like /verse.org/Verse/attribute that many packages reference) registered in ONE batch. The shared module is kept
	// by reference counting, but the class is a separate non-module subtree root that is removed and re-added. The
	// first builder re-adds it (recording its new handle for fixup); the "already exists" branch for the later builders
	// used to drop that pending fixup, leaving the transient {0,1} parent sentinel unresolved so the derived-data bake
	// asserted in GetModuleRawNoLock. This re-registers three such packages at once and verifies the shared class still
	// resolves to its enclosing module.
	auto Populate = [](FRegistryBuilder& Builder)
	{
		Builder.RegisterPath({ .Path { FStrongVersePath(TEXT("/verse.org")) }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal });
		Builder.RegisterPath({ .Path { FStrongVersePath(TEXT("/verse.org/Verse")) }, .Parent { FStrongVersePath(TEXT("/verse.org")) }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal });
		Builder.RegisterPath({ .Path { FStrongVersePath(TEXT("/verse.org/Verse/Shared")) }, .Parent { FStrongVersePath(TEXT("/verse.org/Verse")) }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal });
		Builder.RegisterPath({ .Path { FStrongVersePath(TEXT("/verse.org/Verse/Shared/member")) }, .Parent { FStrongVersePath(TEXT("/verse.org/Verse/Shared")) }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal });
	};

	FVersePathRegistry Registry;

	FRegistryBuilder A(TEXT("PkgA"));
	FRegistryBuilder B(TEXT("PkgB"));
	FRegistryBuilder C(TEXT("PkgC"));
	Populate(A);
	Populate(B);
	Populate(C);

	// Seed so the shared paths already exist before the batch re-register (so the batch exercises remove + re-add).
	Registry.RegisterPackagePaths(A);
	Registry.RegisterPackagePaths(B);
	Registry.RegisterPackagePaths(C);

	// Re-register all three in one batch -- must not assert in the bake.
	TSet<FRegistryBuilder> Batch;
	Batch.Add(A);
	Batch.Add(B);
	Batch.Add(C);
	Registry.RegisterPackagePaths(Batch);

	const FPathHandle SharedHandle = Registry.FindPath(FStrongVersePath(TEXT("/verse.org/Verse/Shared")));
	const FPathHandle ModuleHandle = Registry.FindPath(FStrongVersePath(TEXT("/verse.org/Verse")));
	if (TestTrue(TEXT("shared class is registered after batch re-register"), !SharedHandle.IsNull())
		&& TestTrue(TEXT("shared module is registered after batch re-register"), !ModuleHandle.IsNull()))
	{
		TestEqual(TEXT("shared class resolves to its enclosing module (no dangling {0,1} parent)"),
			Registry.GetModuleNoLock(SharedHandle.Index), ModuleHandle.Index);
	}
}

void FVersePathRegistryTestsBase::RunEpicInternalScopeTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath DomainPath("/example.com");
	const FStrongVersePath RootPath("/example.com/Proj");
	const FStrongVersePath NestedModulePath("/example.com/Proj/Sub");
	const FStrongVersePath NestedClassPath("/example.com/Proj/Sub/ProjClass");
	const FStrongVersePath AssetsModulePath("/example.com/Proj/AssetsSub");
	const FStrongVersePath AssetsDataPath("/example.com/Proj/AssetsSub/ProjAsset");

	// Content package: domain + root + nested module + an EpicInternal-read class.
	auto MakeContentBuilder = [&]()
		{
			FRegistryBuilder Builder(TEXT("Proj"));
			Builder.RegisterPath({ .Path = DomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = RootPath, .Parent = DomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = NestedModulePath, .Parent = RootPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = NestedClassPath, .Parent = NestedModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::EpicInternal });
			return Builder;
		};

	// Sibling package sharing the same root (never capable itself, like an asset-reflection package).
	auto MakeAssetsBuilder = [&]()
		{
			FRegistryBuilder Builder(TEXT("Proj/Assets"));
			Builder.RegisterPath({ .Path = DomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = RootPath, .Parent = DomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = AssetsModulePath, .Parent = RootPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = AssetsDataPath, .Parent = AssetsModulePath, .Kind = EPathKind::Data, .ReadAccess = EAccess::EpicInternal });
			return Builder;
		};

	auto HasFlag = [](const FVersePathRegistry& Registry, const FWeakVersePath Path)
		{
			FPathData PathData;
			return Registry.TryGetPathData(Path, PathData) && PathData.IsEpicInternalScope();
		};

	// Root declared before the append: the root and every row under it are flagged
	{
		FVersePathRegistry Registry;
		Registry.DeclareEpicInternalCapableRoot(RootPath);
		FRegistryBuilder Content = MakeContentBuilder();
		Registry.RegisterPackagePaths(Content);

		TestFalse(TEXT("Domain above the root is not flagged"), HasFlag(Registry, DomainPath));
		TestTrue(TEXT("Root is flagged"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Nested module is flagged"), HasFlag(Registry, NestedModulePath));
		TestTrue(TEXT("Nested class is flagged"), HasFlag(Registry, NestedClassPath));

		TestTrue(TEXT("EpicInternal target readable from a scope under the root"), Registry.CanRead(NestedModulePath, NestedClassPath));
		TestFalse(TEXT("EpicInternal target not readable from outside the root"), Registry.CanRead(DomainPath, NestedClassPath));
	}

	// No declaration: nothing flagged, EpicInternal denied
	{
		FVersePathRegistry Registry;
		FRegistryBuilder Content = MakeContentBuilder();
		Registry.RegisterPackagePaths(Content);

		TestFalse(TEXT("Root not flagged without a declaration"), HasFlag(Registry, RootPath));
		TestFalse(TEXT("Nested class not flagged without a declaration"), HasFlag(Registry, NestedClassPath));
		TestFalse(TEXT("EpicInternal denied without a declaration"), Registry.CanRead(NestedModulePath, NestedClassPath));
	}

	// Two packages share the root: rows from both packages are flagged
	{
		FVersePathRegistry Registry;
		Registry.DeclareEpicInternalCapableRoot(RootPath);
		FRegistryBuilder Assets = MakeAssetsBuilder();
		Registry.RegisterPackagePaths(Assets);

		TestTrue(TEXT("Shared root is flagged"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Sibling package's module is flagged"), HasFlag(Registry, AssetsModulePath));
		TestTrue(TEXT("Sibling package's EpicInternal data readable from under the root"), Registry.CanRead(AssetsModulePath, AssetsDataPath));

		FRegistryBuilder Content = MakeContentBuilder();
		Registry.RegisterPackagePaths(Content);
		TestTrue(TEXT("Shared root stays flagged"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Content package rows are flagged"), HasFlag(Registry, NestedClassPath));
	}

	// Declaring after the rows exist does not update them
	{
		FVersePathRegistry Registry;
		FRegistryBuilder Content = MakeContentBuilder();
		Registry.RegisterPackagePaths(Content);

		Registry.DeclareEpicInternalCapableRoot(RootPath);

		TestFalse(TEXT("Existing row not flagged by a late declaration"), HasFlag(Registry, RootPath));
		TestFalse(TEXT("EpicInternal still denied after a late declaration"), Registry.CanRead(NestedModulePath, NestedClassPath));
	}

	// Seeded domain, declared twice: everything under the domain is flagged
	{
		FVersePathRegistry Registry;
		Registry.DeclareEpicInternalCapableRoot(DomainPath);
		Registry.DeclareEpicInternalCapableRoot(DomainPath);
		FRegistryBuilder Content = MakeContentBuilder();
		Registry.RegisterPackagePaths(Content);

		TestTrue(TEXT("Seeded domain row is flagged"), HasFlag(Registry, DomainPath));
		TestTrue(TEXT("Rows under a seeded domain are flagged"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("EpicInternal readable under a seeded domain"), Registry.CanRead(NestedModulePath, NestedClassPath));
	}

	// Re-appending the same package keeps the flags
	{
		FVersePathRegistry Registry;
		Registry.DeclareEpicInternalCapableRoot(RootPath);
		{
			FRegistryBuilder Content = MakeContentBuilder();
			Registry.RegisterPackagePaths(Content);
		}
		const FPathHandle RootHandleBefore = Registry.FindPath(RootPath);

		{
			FRegistryBuilder Content = MakeContentBuilder();
			Registry.RegisterPackagePaths(Content);
		}

		TestTrue(TEXT("Root stays flagged across a re-append"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Re-created class row is flagged"), HasFlag(Registry, NestedClassPath));
		TestEqual(TEXT("Surviving module row keeps its handle"), Registry.FindPath(RootPath), RootHandleBefore);
		TestTrue(TEXT("EpicInternal still readable after the re-append"), Registry.CanRead(NestedModulePath, NestedClassPath));
	}
}

void FVersePathRegistryTestsBase::RunArchiveSerializationTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	auto VerifyBuildersEqual = [](const FRegistryBuilder& Expected, const FRegistryBuilder& Actual)
		{
			TestEqual(TEXT("Package name should roundtrip"), Actual.GetPackageName(), Expected.GetPackageName());
			if (!TestEqual(TEXT("Path count should roundtrip"), Actual.Num(), Expected.Num()))
			{
				return;
			}

			for (const FRegistryBuilder::FPathDesc& ExpectedDesc : Expected.PathDescs)
			{
				const FString ExpectedPath = FString::Printf(TEXT("%hs"), *ExpectedDesc.Path.ToString());

				FRegistryBuilder::FPathDesc ActualDesc;
				if (!TestTrue(FString::Printf(TEXT("Expected to find deserialized path %s"), *ExpectedPath),
					Actual.Find(ExpectedDesc.Path, ActualDesc)))
				{
					continue;
				}

				// Scope/interface arrays are order-preserving through serialization, so an ordered compare is correct
				TestEqual(FString::Printf(TEXT("%s: Path"), *ExpectedPath), ActualDesc.Path, ExpectedDesc.Path);
				TestEqual(FString::Printf(TEXT("%s: Parent"), *ExpectedPath), ActualDesc.Parent, ExpectedDesc.Parent);
				TestEqual(FString::Printf(TEXT("%s: Kind"), *ExpectedPath), ActualDesc.Kind, ExpectedDesc.Kind);
				TestEqual(FString::Printf(TEXT("%s: Flags"), *ExpectedPath), static_cast<uint8>(ActualDesc.Flags), static_cast<uint8>(ExpectedDesc.Flags));
				TestEqual(FString::Printf(TEXT("%s: ReadAccess"), *ExpectedPath), ActualDesc.ReadAccess, ExpectedDesc.ReadAccess);
				TestEqual(FString::Printf(TEXT("%s: WriteAccess"), *ExpectedPath), ActualDesc.WriteAccess, ExpectedDesc.WriteAccess);
				TestEqual(FString::Printf(TEXT("%s: ConstructorAccess"), *ExpectedPath), ActualDesc.ConstructorAccess, ExpectedDesc.ConstructorAccess);
				TestEqual(FString::Printf(TEXT("%s: ClassSuper"), *ExpectedPath), ActualDesc.ClassSuper, ExpectedDesc.ClassSuper);
				TestEqual(FString::Printf(TEXT("%s: TypeAliasTarget"), *ExpectedPath), ActualDesc.TypeAliasTarget, ExpectedDesc.TypeAliasTarget);
				TestTrue(FString::Printf(TEXT("%s: ReadScopeAccessPaths"), *ExpectedPath), Algo::Compare(ActualDesc.ReadScopeAccessPaths, ExpectedDesc.ReadScopeAccessPaths));
				TestTrue(FString::Printf(TEXT("%s: WriteScopeAccessPaths"), *ExpectedPath), Algo::Compare(ActualDesc.WriteScopeAccessPaths, ExpectedDesc.WriteScopeAccessPaths));
				TestTrue(FString::Printf(TEXT("%s: ConstructorScopeAccessPaths"), *ExpectedPath), Algo::Compare(ActualDesc.ConstructorScopeAccessPaths, ExpectedDesc.ConstructorScopeAccessPaths));
				TestTrue(FString::Printf(TEXT("%s: Interfaces"), *ExpectedPath), Algo::Compare(ActualDesc.Interfaces, ExpectedDesc.Interfaces));
			}
		};

	FRegistryBuilder Expected(TEXT("/some-guid/Package/_Verse"));
	// Module (public)
	Expected.RegisterPath({ .Path { "/me@fortnite.com" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	// Interface with an interface list
	Expected.RegisterPath({ .Path { "/me@fortnite.com/IFace" }, .Parent { "/me@fortnite.com" }, .Kind = EPathKind::Interface,
		.ReadAccess = EAccess::Internal,
		.Interfaces = { FStrongVersePath{ "/me@fortnite.com/BaseIFace" } } });
	// Class with ClassSuper, constructor access + constructor scope, and interfaces
	Expected.RegisterPath({ .Path { "/me@fortnite.com/ClassA" }, .Parent { "/me@fortnite.com" }, .Kind = EPathKind::Class,
		.ReadAccess = EAccess::Public,
		.ConstructorAccess = EAccess::Scoped,
		.ConstructorScopeAccessPaths = { FStrongVersePath{ "/me@fortnite.com/IFace" } },
		.ClassSuper { "/me@fortnite.com/BaseClass" },
		.Interfaces = { FStrongVersePath{ "/me@fortnite.com/IFace" }, FStrongVersePath{ "/me@fortnite.com/NotSeenInterface" } } });
	// Var Data with distinct read/write access and a write scope (exercises the Var/write branch)
	Expected.RegisterPath({ .Path { "/me@fortnite.com/ClassA/Field" }, .Parent { "/me@fortnite.com/ClassA" }, .Kind = EPathKind::Data,
		.ReadAccess = EAccess::Public,
		.WriteAccess = EAccess::Scoped,
		.ReadScopeAccessPaths = { FStrongVersePath{ "/me@fortnite.com" } },
		.WriteScopeAccessPaths = { FStrongVersePath{ "/me@fortnite.com/ClassA" } },
		.Flags = EFlags::Var });
	// Function with constructor access
	Expected.RegisterPath({ .Path { "/me@fortnite.com/ClassA/Method" }, .Parent { "/me@fortnite.com/ClassA" }, .Kind = EPathKind::Function,
		.ReadAccess = EAccess::Internal,
		.ConstructorAccess = EAccess::Internal });
	// Alias with a type-alias target
	Expected.RegisterPath({ .Path { "/me@fortnite.com/AliasA" }, .Parent { "/me@fortnite.com" }, .Kind = EPathKind::Alias,
		.ReadAccess = EAccess::Public,
		.TypeAliasTarget { "/me@fortnite.com/ClassA" } });

	TArray<uint8> Buffer;
	FCustomVersionContainer WrittenVersions;
	{
		FMemoryWriter MemWriter(Buffer);
		MemWriter << Expected;
		// Memory archives don't embed custom versions in the package summary so track it here to confirm it's written end to end
		WrittenVersions = MemWriter.GetCustomVersions();
		TestTrue(TEXT("Serialization should register a custom version"), WrittenVersions.GetAllVersions().Num() > 0);
	}

	FRegistryBuilder Actual;
	{
		FMemoryReader MemReader(Buffer);
		MemReader.SetCustomVersions(WrittenVersions);
		MemReader << Actual;
	}

	VerifyBuildersEqual(Expected, Actual);
}

void FVersePathRegistryTestsBase::RunBatchAppendDependencyOrderTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Add paths from two builders where one has a pathdesc that refers to a path from the other builder.
	// Ensure that Append doesn't depend on the builder order
	const FStrongVersePath ModuleAPath("/ModuleA");
	const FStrongVersePath ClassAPath("/ModuleA/ClassA");
	const FStrongVersePath ModuleBPath("/ModuleB");
	const FStrongVersePath ClassBPath("/ModuleB/ClassB");

	const FName APackageName(TEXT("PackageA"));
	const FName BPackageName(TEXT("PackageB"));
	FRegistryBuilder ABuilder(APackageName);
	TestTrue(TEXT("Expect path registration to succeed"), ABuilder.RegisterPath(
		{ .Path { ModuleAPath }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
	TestTrue(TEXT("Expect path registration to succeed"), ABuilder.RegisterPath(
		{ .Path { ClassAPath }, .Parent { ModuleAPath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));

	FRegistryBuilder BBuilder(BPackageName);
	TestTrue(TEXT("Expect path registration to succeed"), BBuilder.RegisterPath(
		{ .Path { ModuleBPath }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
	TestTrue(TEXT("Expect path registration to succeed"), BBuilder.RegisterPath(
		{ .Path { ClassBPath }, .Parent { ModuleBPath }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
		  .ClassSuper { ClassAPath } // This is our cross builder reference
		}));

	auto AppendAndVerify = [&ClassAPath, &ClassBPath](TSet<FRegistryBuilder>& Builders)
		{
			FVersePathRegistry Registry;
			Registry.RegisterPackagePaths(Builders);

			const FPathHandle ClassAHandle = Registry.FindPath(ClassAPath);
			TestFalse(TEXT("ClassA should be registered"), ClassAHandle.IsNull());

			FPathData ClassBData;
			if (TestTrue(TEXT("ClassB should be registered"), Registry.TryGetPathData(ClassBPath, ClassBData)))
			{
				TestFalse(TEXT("Cross-package ClassSuper should not be nulled out"), ClassBData.ClassSuper.IsNull());
				TestEqual(TEXT("Cross-package ClassSuper should resolve to the ClassA"), ClassBData.ClassSuper, ClassAHandle);
			}
		};

	// Run the test twice so we can confirm it works for either order for how the cross builder reference is added.
	// Since we append via TSet, we swap the PackageName so we can change the order of the contents being appended to the registry
	TSet<FRegistryBuilder> Builders;
	Builders.Add(ABuilder);
	Builders.Add(BBuilder);
	AppendAndVerify(Builders);

	Builders.Reset();
	ABuilder.SetPackageName(BPackageName);
	BBuilder.SetPackageName(APackageName);

	Builders.Add(ABuilder);
	Builders.Add(BBuilder);
	AppendAndVerify(Builders);
}

void FVersePathRegistryTestsBase::RunSharedModuleReferenceCountingTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A module can be defined by more than one package. It must remain registered until the last
	// referencing package stops referencing it. 
	const FStrongVersePath SharedModule("/shared");
	const FStrongVersePath Package1Class("/shared/A");
	const FStrongVersePath Package2Class("/shared/B");
	const FStrongVersePath OtherModule("/other");
	const FStrongVersePath Package2NewClass("/other/C");

	FVersePathRegistry Registry;

	// Package 1 references the shared module.
	{
		FRegistryBuilder Package1(TEXT("Package1"));
		TestTrue(TEXT("Expect path registration to succeed"), Package1.RegisterPath(
			{ .Path { SharedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
		TestTrue(TEXT("Expect path registration to succeed"), Package1.RegisterPath(
			{ .Path { Package1Class }, .Parent { SharedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));
		Registry.RegisterPackagePaths(Package1);
	}

	// Package 2 references the same shared module.
	{
		FRegistryBuilder Package2(TEXT("Package2"));
		TestTrue(TEXT("Expect path registration to succeed"), Package2.RegisterPath(
			{ .Path { SharedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
		TestTrue(TEXT("Expect path registration to succeed"), Package2.RegisterPath(
			{ .Path { Package2Class }, .Parent { SharedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));
		Registry.RegisterPackagePaths(Package2);
	}

	TestFalse(TEXT("Shared module should be registered"), Registry.FindPath(SharedModule).IsNull());
	TestFalse(TEXT("Package 1's class should be registered"), Registry.FindPath(Package1Class).IsNull());
	TestFalse(TEXT("Package 2's class should be registered"), Registry.FindPath(Package2Class).IsNull());

	// Re-register Package 2 so it no longer references the shared module. Removing Package 2's prior registration must
	// not evict the shared module (Package 1 still references it) nor Package 1's paths beneath it.
	{
		FRegistryBuilder Package2(TEXT("Package2"));
		TestTrue(TEXT("Expect path registration to succeed"), Package2.RegisterPath(
			{ .Path { OtherModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
		TestTrue(TEXT("Expect path registration to succeed"), Package2.RegisterPath(
			{ .Path { Package2NewClass }, .Parent { OtherModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));
		Registry.RegisterPackagePaths(Package2);
	}

	TestFalse(TEXT("Shared module should survive a sibling package's re-registration"), Registry.FindPath(SharedModule).IsNull());
	TestFalse(TEXT("Package 1's class should survive a sibling package's re-registration"), Registry.FindPath(Package1Class).IsNull());
	TestTrue(TEXT("Package 2's old class should be removed"), Registry.FindPath(Package2Class).IsNull());
	TestFalse(TEXT("Package 2's new class should be registered"), Registry.FindPath(Package2NewClass).IsNull());
}

void FVersePathRegistryTestsBase::RunPathKindChangeOnReRegistrationTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A package's builder can re-register a path under a different kind (e.g. a class becomes a module across edits). The old
	// path must be fully replaced by the new one (dropping children if any)
	{
		const FStrongVersePath Root("/pkg");
		const FStrongVersePath C("/pkg/C");
		const FStrongVersePath CMember("/pkg/C/Member");
		const FStrongVersePath CChild("/pkg/C/Inner");

		FVersePathRegistry Registry;

		// Register Pkg with C as a class
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { C }, .Parent { Root }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { CMember }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public }));
			Registry.RegisterPackagePaths(Builder);
		}

		FPathData CData;
		if (TestTrue(TEXT("C should be registered"), Registry.TryGetPathData(C, CData)))
		{
			TestEqual(TEXT("C should be a class"), CData.Kind, EPathKind::Class);
		}
		FPathData CMemberData;
		if (TestTrue(TEXT("CMember should be registered"), Registry.TryGetPathData(CMember, CMemberData)))
		{
			TestEqual(TEXT("CMember should be Data"), CMemberData.Kind, EPathKind::Data);
		}

		// Re-registration Pkg but C is now a module with a child underneath it.
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { C }, .Parent { Root }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { CChild }, .Parent { C }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));
			Registry.RegisterPackagePaths(Builder);
		}

		if (TestTrue(TEXT("C should still be registered after the kind change"), Registry.TryGetPathData(C, CData)))
		{
			TestEqual(TEXT("C should now be a module"), CData.Kind, EPathKind::Module);
		}
		TestFalse(TEXT("CMember should no longer be registered"), Registry.TryGetPathData(CMember, CMemberData));

		FPathData ChildData;
		if (TestTrue(TEXT("C's child should be registered"), Registry.TryGetPathData(CChild, ChildData)))
		{
			TestFalse(TEXT("C's child's parent should resolve to C, not be nulled out"), ChildData.Parent.IsNull());
		}
	}

	// Opposite(ish) of the test above, a module (with children) becomes a non-module (function)
	{
		const FStrongVersePath Root("/pkg");
		const FStrongVersePath X("/pkg/X");
		const FStrongVersePath Y("/pkg/X/Y");
		const FStrongVersePath YData("/pkg/X/Y/D");
		const FStrongVersePath Z("/pkg/X/Z");

		FVersePathRegistry Registry;

		// Register Pkg with X as a module with a class Y (which has a data member D)
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { X }, .Parent { Root }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { Y }, .Parent { X }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { YData }, .Parent { Y }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder);
		}
		TestFalse(TEXT("X (module) registered"), Registry.FindPath(X).IsNull());
		TestFalse(TEXT("Y registered"), Registry.FindPath(Y).IsNull());

		// Re-register Pkg with X now as a function with no children
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { X }, .Parent { Root }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder);
		}

		FPathData XData;
		if (TestTrue(TEXT("X still registered after module->function"), Registry.TryGetPathData(X, XData)))
		{
			TestEqual(TEXT("X is now a function"), XData.Kind, EPathKind::Function);
		}
		TestTrue(TEXT("Old child Y removed (does not apply to a function)"), Registry.FindPath(Y).IsNull());
		TestTrue(TEXT("Old grandchild D removed"), Registry.FindPath(YData).IsNull());

		// Re-register Pkg with X back as a module again with a different child
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { X }, .Parent { Root }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { Z }, .Parent { X }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder);
		}
		if (TestTrue(TEXT("X registered after function->module"), Registry.TryGetPathData(X, XData)))
		{
			TestEqual(TEXT("X is a module again"), XData.Kind, EPathKind::Module);
		}

		FPathData ZData;
		if (TestTrue(TEXT("New child Z registered"), Registry.TryGetPathData(Z, ZData)))
		{
			TestFalse(TEXT("Z's parent resolves to X"), ZData.Parent.IsNull());
		}
		TestTrue(TEXT("Stale child Y still gone"), Registry.FindPath(Y).IsNull());
	}

	// Test cross package module definitions, changing the module definition, and validating that our internal module path -> package tracking is correct
	{
		const FName PkgAName(TEXT("pkg_a"));
		const FName PkgBName(TEXT("pkg_b"));
		const FStrongVersePath PkgA("/pkg_a");
		const FStrongVersePath PkgA_A("/pkg_a/A");
		const FStrongVersePath PkgB("/pkg_b");
		const FStrongVersePath PkgB_B("/pkg_b/B");

		FVersePathRegistry Registry;

		// Register Pkg_A with module /PkgA/A. Register Pkg_B with the same module /PkgA/A definition (only really applies for VNI types)
		{
			FRegistryBuilder ABuilder(PkgAName);
			ABuilder.RegisterPath({ .Path { PkgA }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			ABuilder.RegisterPath({ .Path { PkgA_A }, .Parent { PkgA }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

			FRegistryBuilder BBuilder(PkgBName);
			BBuilder.RegisterPath({ .Path { PkgB }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			BBuilder.RegisterPath({ .Path { PkgB_B }, .Parent { PkgB }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public,
				.ReadScopeAccessPaths = {PkgA_A} // reference to module
				});
			// redefinition of PkgA_A as defined in ABuilder (happens with VNI packages)
			BBuilder.RegisterPath({ .Path { PkgA }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			BBuilder.RegisterPath({ .Path { PkgA_A }, .Parent { PkgA }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

			TSet<FRegistryBuilder> Builders = { ABuilder, BBuilder };
			Registry.RegisterPackagePaths(Builders);

			TMap<FWeakVersePath, TSet<FName>> ExpectedModuleToReferencingPackages;
			ExpectedModuleToReferencingPackages.Add(PkgA, { PkgAName, PkgBName });
			ExpectedModuleToReferencingPackages.Add(PkgA_A, { PkgAName, PkgBName });
			ExpectedModuleToReferencingPackages.Add(PkgB, { PkgBName });
			ExpectedModuleToReferencingPackages.Add(PkgB_B, { PkgBName });
			const TMap<FWeakVersePath, TSet<FName>>& ActualModuleToReferencingPackages = Registry.GetModuleToReferencingPackages();
			if (TestEqual(TEXT("Expected module to referencing packages maps to be the same size"), ExpectedModuleToReferencingPackages.Num(), ActualModuleToReferencingPackages.Num()))
			{
				for (TPair<FWeakVersePath, TSet<FName>>& ExpectedPair : ExpectedModuleToReferencingPackages)
				{
					if (TestTrue(TEXT("Expected to find module"), ActualModuleToReferencingPackages.Contains(ExpectedPair.Key)))
					{
						TestTrue(TEXT("Expected to module to have same referencing packages"), Algo::CompareSet(ActualModuleToReferencingPackages[ExpectedPair.Key], ExpectedPair.Value, FNameLexicalLess()) == 0);
					}
				}
			}

			FPathData Data;
			if (TestTrue(TEXT("PkgA_A registered"), Registry.TryGetPathData(PkgA_A, Data)))
			{
				TestEqual(TEXT("PkgA_A is a module"), Data.Kind, EPathKind::Module);
			}
			if (TestTrue(TEXT("PkgB_B registered"), Registry.TryGetPathData(PkgB_B, Data)))
			{
				TestEqual(TEXT("PkgB_B is a module"), Data.Kind, EPathKind::Module);
			}
		}

		// Re-Register Pkg_A with /PkgA/A changed to a class. Register Pkg_B, removing /PkgA
		{
			FRegistryBuilder ABuilder(PkgAName);
			ABuilder.RegisterPath({ .Path { PkgA }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			ABuilder.RegisterPath({ .Path { PkgA_A }, .Parent { PkgA }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });

			FRegistryBuilder BBuilder(PkgBName);
			BBuilder.RegisterPath({ .Path { PkgB }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

			TSet<FRegistryBuilder> Builders = { ABuilder, BBuilder };
			UE::VersePathRegistry::FRegistryEvents Events;
			Registry.RegisterPackagePaths(Builders, &Events);

			if (TestEqual(TEXT("Expect removed paths count to match"), Events.RemovedPaths.Num(), 1))
			{
				TestEqual(TEXT("Expected to remove PkgB_B"), Events.RemovedPaths.FindArbitraryElement()->Value, PkgB_B);
			}

			TMap<FWeakVersePath, TSet<FName>> ExpectedModuleToReferencingPackages;
			// Since PkgA_A was changed to class, and we removed the definition from package b we only have two modules, one in each package.
			ExpectedModuleToReferencingPackages.Add(PkgA, { PkgAName });
			ExpectedModuleToReferencingPackages.Add(PkgB, { PkgBName });
			const TMap<FWeakVersePath, TSet<FName>>& ActualModuleToReferencingPackages = Registry.GetModuleToReferencingPackages();
			if (TestEqual(TEXT("Expected module to referencing packages maps to be the same size"), ExpectedModuleToReferencingPackages.Num(), ActualModuleToReferencingPackages.Num()))
			{
				for (TPair<FWeakVersePath, TSet<FName>>& ExpectedPair : ExpectedModuleToReferencingPackages)
				{
					if (TestTrue(TEXT("Expected to find module"), ActualModuleToReferencingPackages.Contains(ExpectedPair.Key)))
					{
						TestTrue(TEXT("Expected to module to have same referencing packages"), Algo::CompareSet(ActualModuleToReferencingPackages[ExpectedPair.Key], ExpectedPair.Value, FNameLexicalLess()) == 0);
					}
				}
			}

			FPathData Data;
			if (TestTrue(TEXT("PkgA is still registered"), Registry.TryGetPathData(PkgA, Data)))
			{
				TestEqual(TEXT("PkgA is a module"), Data.Kind, EPathKind::Module);
			}
			if (TestTrue(TEXT("PkgA_A is still registered"), Registry.TryGetPathData(PkgA_A, Data)))
			{
				TestEqual(TEXT("PkgA_A is a class"), Data.Kind, EPathKind::Class);
			}
			if (TestTrue(TEXT("PkgB is still registered"), Registry.TryGetPathData(PkgB, Data)))
			{
				TestEqual(TEXT("PkgB is a module"), Data.Kind, EPathKind::Module);
			}
			TestFalse(TEXT("PkgB_B not registered"), Registry.TryGetPathData(PkgB_B, Data));
		}

		// Re-Register Pkg_A with /PkgA/A removed. Register Pkg_B, removing /PkgB
		{
			FRegistryBuilder ABuilder(PkgAName);
			ABuilder.RegisterPath({ .Path { PkgA }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

			FRegistryBuilder BBuilder(PkgBName);
			// Empty package B

			TSet<FRegistryBuilder> Builders = { ABuilder, BBuilder };
			Registry.RegisterPackagePaths(Builders);

			TMap<FWeakVersePath, TSet<FName>> ExpectedModuleToReferencingPackages;
			ExpectedModuleToReferencingPackages.Add(PkgA, { PkgAName});
			const TMap<FWeakVersePath, TSet<FName>>& ActualModuleToReferencingPackages = Registry.GetModuleToReferencingPackages();
			if (TestEqual(TEXT("Expected module to referencing packages maps to be the same size"), ExpectedModuleToReferencingPackages.Num(), ActualModuleToReferencingPackages.Num()))
			{
				for (TPair<FWeakVersePath, TSet<FName>>& ExpectedPair : ExpectedModuleToReferencingPackages)
				{
					if (TestTrue(TEXT("Expected to find module"), ActualModuleToReferencingPackages.Contains(ExpectedPair.Key)))
					{
						TestTrue(TEXT("Expected to module to have same referencing packages"), Algo::CompareSet(ActualModuleToReferencingPackages[ExpectedPair.Key], ExpectedPair.Value, FNameLexicalLess()) == 0);
					}
				}
			}

			FPathData Data;
			if (TestTrue(TEXT("PkgA is still registered"), Registry.TryGetPathData(PkgA, Data)))
			{
				TestEqual(TEXT("PkgA is a module"), Data.Kind, EPathKind::Module);
			}
			TestFalse(TEXT("PkgA_A should be removed"), Registry.TryGetPathData(PkgA_A, Data));
			TestFalse(TEXT("PkgB should be removed"), Registry.TryGetPathData(PkgB, Data));
			TestFalse(TEXT("PkgB_B should be removed"), Registry.TryGetPathData(PkgB_B, Data));
		}
	}
}

void FVersePathRegistryTestsBase::RunRegisterUnregisterTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FName PkgName(TEXT("SoloPackage"));
	const FStrongVersePath Root("/solo");
	const FStrongVersePath Class("/solo/C");
	const FStrongVersePath Member("/solo/C/M");

	FVersePathRegistry Registry;

	FRegistryBuilder Builder(PkgName);
	Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { Class }, .Parent { Root }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { Member }, .Parent { Class }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Registry.RegisterPackagePaths(Builder);

	TestEqual(TEXT("All three paths registered"), Registry.Num(), 3);

	FRegistryEvents Events;
	Registry.UnregisterPackagePaths(PkgName, &Events);

	TestEqual(TEXT("Registry empty after unregister"), Registry.Num(), 0);
	TestEqual(TEXT("Root removed"), Registry.FindPath(Root), FPathHandle::Null);
	TestEqual(TEXT("Class removed"), Registry.FindPath(Class), FPathHandle::Null);
	TestEqual(TEXT("Member removed"), Registry.FindPath(Member), FPathHandle::Null);
	TestEqual(TEXT("Removed event carries all three paths"), Events.RemovedPaths.Num(), 3);
	TestEqual(TEXT("No added paths on unregister"), Events.AddedPaths.Num(), 0);
	TestEqual(TEXT("No updated paths on unregister"), Events.UpdatedPaths.Num(), 0);

	// Unregistering an unknown / already removed package is a no-op
	FRegistryEvents EmptyEvents;
	Registry.UnregisterPackagePaths(PkgName, &EmptyEvents);
	TestEqual(TEXT("Re-unregister is a no-op"), EmptyEvents.Num(), 0);
	Registry.UnregisterPackagePaths(FName(), &EmptyEvents);
	TestEqual(TEXT("Unregister None is a no-op"), EmptyEvents.Num(), 0);

	// Two packages sharing a module. Unregistering one must keep the shared module and its children
	{
		const FName Pkg1(TEXT("Pkg1"));
		const FName Pkg2(TEXT("Pkg2"));
		const FStrongVersePath Shared("/shared");
		const FStrongVersePath P1Class("/shared/A");
		const FStrongVersePath P2Class("/shared/B");

		FVersePathRegistry Reg;

		FRegistryBuilder B1(Pkg1);
		B1.RegisterPath({ .Path { Shared }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B1.RegisterPath({ .Path { P1Class }, .Parent { Shared }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Reg.RegisterPackagePaths(B1);

		FRegistryBuilder B2(Pkg2);
		B2.RegisterPath({ .Path { Shared }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B2.RegisterPath({ .Path { P2Class }, .Parent { Shared }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Reg.RegisterPackagePaths(B2);

		TestFalse(TEXT("Shared registered"), Reg.FindPath(Shared).IsNull());
		TestFalse(TEXT("Pkg1 class registered"), Reg.FindPath(P1Class).IsNull());
		TestFalse(TEXT("Pkg2 class registered"), Reg.FindPath(P2Class).IsNull());

		// Unregister Pkg1. Shared module survives
		FRegistryEvents Events1;
		Reg.UnregisterPackagePaths(Pkg1, &Events1);
		TestFalse(TEXT("Shared survives Pkg1 unregister"), Reg.FindPath(Shared).IsNull());
		TestTrue(TEXT("Pkg1 class removed"), Reg.FindPath(P1Class).IsNull());
		TestFalse(TEXT("Pkg2 class survives"), Reg.FindPath(P2Class).IsNull());
		TestEqual(TEXT("Only Pkg1's class reported removed"), Events1.RemovedPaths.Num(), 1);

		// Unregister Pkg2. Last reference is gone, so the shared module is removed too
		FRegistryEvents Events2;
		Reg.UnregisterPackagePaths(Pkg2, &Events2);
		TestTrue(TEXT("Shared removed once last referencer gone"), Reg.FindPath(Shared).IsNull());
		TestTrue(TEXT("Pkg2 class removed"), Reg.FindPath(P2Class).IsNull());
		TestEqual(TEXT("Registry empty"), Reg.Num(), 0);
		TestEqual(TEXT("Shared + Pkg2 class reported removed"), Events2.RemovedPaths.Num(), 2);
	}

	// Re-registering a package (kind change / new paths) and then unregistering must fully clean up, leaving
	// nothing stale in PackageToRoots or ModuleToReferencingPackages
	{
		const FName Pkg(TEXT("Churn"));
		const FStrongVersePath ChurnRoot("/churn");
		const FStrongVersePath AsClass("/churn/C");
		const FStrongVersePath AsClassMember("/churn/C/M");
		const FStrongVersePath AsModuleChild("/churn/C/Inner");

		FVersePathRegistry Reg;

		FRegistryBuilder First(Pkg);
		First.RegisterPath({ .Path { ChurnRoot }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		First.RegisterPath({ .Path { AsClass }, .Parent { ChurnRoot }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		First.RegisterPath({ .Path { AsClassMember }, .Parent { AsClass }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Reg.RegisterPackagePaths(First);

		// Re-register but /churn/C flips class -> module with a different child. The member child paths must drop
		FRegistryBuilder Second(Pkg);
		Second.RegisterPath({ .Path { ChurnRoot }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Second.RegisterPath({ .Path { AsClass }, .Parent { ChurnRoot }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Second.RegisterPath({ .Path { AsModuleChild }, .Parent { AsClass }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Reg.RegisterPackagePaths(Second);

		TestTrue(TEXT("Old member gone after re-register"), Reg.FindPath(AsClassMember).IsNull());
		TestFalse(TEXT("New child present after re-register"), Reg.FindPath(AsModuleChild).IsNull());

		// Unregister removes everything Churn added
		Reg.UnregisterPackagePaths(Pkg);
		TestEqual(TEXT("Registry empty after churn unregister"), Reg.Num(), 0);
		TestTrue(TEXT("Root removed"), Reg.FindPath(ChurnRoot).IsNull());
		TestTrue(TEXT("Re-register child removed"), Reg.FindPath(AsModuleChild).IsNull());

		// Re-registering after unregister must succeed cleanly (no stale PackageToRoots entry)
		Reg.RegisterPackagePaths(First);
		TestEqual(TEXT("Clean re-register after unregister"), Reg.Num(), 3);
		TestFalse(TEXT("Member back"), Reg.FindPath(AsClassMember).IsNull());
	}

	// Nested shared modules. Two packages share a parent module and a nested sub-module. Unregistering one
	// package keeps both shared modules alive for the other, removing only the unregistered leaf
	{
		const FName Pkg1(TEXT("NestA"));
		const FName Pkg2(TEXT("NestB"));
		const FStrongVersePath NestRoot("/nest");
		const FStrongVersePath Sub("/nest/sub");
		const FStrongVersePath Leaf1("/nest/sub/A");
		const FStrongVersePath Leaf2("/nest/sub/B");

		auto MakeBuilder = [&](const FName Name, const FStrongVersePath& Leaf)
			{
				FRegistryBuilder B(Name);
				B.RegisterPath({ .Path { NestRoot }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				B.RegisterPath({ .Path { Sub }, .Parent { NestRoot }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				B.RegisterPath({ .Path { Leaf }, .Parent { Sub }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
				return B;
			};

		FVersePathRegistry Reg;
		FRegistryBuilder B1 = MakeBuilder(Pkg1, Leaf1);
		FRegistryBuilder B2 = MakeBuilder(Pkg2, Leaf2);
		Reg.RegisterPackagePaths(B1);
		Reg.RegisterPackagePaths(B2);

		Reg.UnregisterPackagePaths(Pkg1);
		TestFalse(TEXT("Shared root survives"), Reg.FindPath(NestRoot).IsNull());
		TestFalse(TEXT("Shared sub-module survives"), Reg.FindPath(Sub).IsNull());
		TestTrue(TEXT("Pkg1 leaf removed"), Reg.FindPath(Leaf1).IsNull());
		TestFalse(TEXT("Pkg2 leaf survives"), Reg.FindPath(Leaf2).IsNull());

		Reg.UnregisterPackagePaths(Pkg2);
		TestEqual(TEXT("Everything gone after both unregister"), Reg.Num(), 0);
	}
}

void FVersePathRegistryTestsBase::RunEditorIgnoreAccessSpecifiersTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath OwnerModulePath("/example.com/Owner");
	const FStrongVersePath OwnerClassPath("/example.com/Owner/OwnerClass");
	const FStrongVersePath EditorIgnoreAccessSpecifiersFieldPath("/example.com/Owner/OwnerClass/EditorIgnoreAccessSpecifiersField");
	const FStrongVersePath PrivateFieldPath("/example.com/Owner/OwnerClass/PrivateField");
	const FStrongVersePath ForeignModulePath("/example.com/Foreign");

	FRegistryBuilder Builder(TEXT("Owner"));
	Builder.RegisterPath({ .Path = OwnerModulePath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path = OwnerClassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path = EditorIgnoreAccessSpecifiersFieldPath, .Parent = OwnerClassPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private, .Flags = EFlags::EditorIgnoreAccessSpecifiers });
	Builder.RegisterPath({ .Path = PrivateFieldPath, .Parent = OwnerClassPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private });
	Builder.RegisterPath({ .Path = ForeignModulePath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	auto HasEditorIgnoreAccessSpecifiersFlag = [](const FVersePathRegistry& Registry, const FWeakVersePath Path)
		{
			FPathData PathData;
			return Registry.TryGetPathData(Path, PathData) && PathData.IsEditorIgnoreAccessSpecifiers();
		};

	{
		FVersePathRegistry Registry;
		Registry.RegisterPackagePaths(Builder);

		TestTrue(TEXT("EditorIgnoreAccessSpecifiers flag survives registration"), HasEditorIgnoreAccessSpecifiersFlag(Registry, EditorIgnoreAccessSpecifiersFieldPath));
		TestFalse(TEXT("Untagged sibling has no EditorIgnoreAccessSpecifiers flag"), HasEditorIgnoreAccessSpecifiersFlag(Registry, PrivateFieldPath));

		TestTrue(TEXT("EditorIgnoreAccessSpecifiers private field readable from its own class"), Registry.CanRead(OwnerClassPath, EditorIgnoreAccessSpecifiersFieldPath));
		TestFalse(TEXT("Untagged private field unreadable from a foreign module"), Registry.CanRead(ForeignModulePath, PrivateFieldPath));
		// The flag is for editor access providers and data validation to act on; registry access keeps the declared specifier
		TestFalse(TEXT("EditorIgnoreAccessSpecifiers private field still unreadable from a foreign module"), Registry.CanRead(ForeignModulePath, EditorIgnoreAccessSpecifiersFieldPath));
	}

	auto RoundTrip = [&Builder](bool bFilterEditorOnly)
		{
			TArray<uint8> Buffer;
			FCustomVersionContainer WrittenVersions;
			{
				FMemoryWriter MemWriter(Buffer);
				MemWriter.SetFilterEditorOnly(bFilterEditorOnly);
				MemWriter << Builder;
				WrittenVersions = MemWriter.GetCustomVersions();
			}

			FRegistryBuilder Loaded;
			FMemoryReader MemReader(Buffer);
			MemReader.SetCustomVersions(WrittenVersions);
			MemReader << Loaded;
			return Loaded;
		};

	auto LoadedHasEditorIgnoreAccessSpecifiersFlag = [&EditorIgnoreAccessSpecifiersFieldPath](const FRegistryBuilder& Loaded)
		{
			FRegistryBuilder::FPathDesc PathDesc;
			return Loaded.Find(EditorIgnoreAccessSpecifiersFieldPath, PathDesc) && EnumHasAnyFlags(PathDesc.Flags, EFlags::EditorIgnoreAccessSpecifiers);
		};

	TestTrue(TEXT("EditorIgnoreAccessSpecifiers flag kept when editor-only data is kept"), LoadedHasEditorIgnoreAccessSpecifiersFlag(RoundTrip(false)));
	// Cooked editors load payloads saved with editor-only data filtered
	TestTrue(TEXT("EditorIgnoreAccessSpecifiers flag kept when editor-only data is filtered"), LoadedHasEditorIgnoreAccessSpecifiersFlag(RoundTrip(true)));
}

// Simulate how a VM object will serialize an index pointing into a registry blob and must be able to 
// resolve the weak verse path from that index, even after the blob is deserialized+registered+ResetAfterLoad.
void FVersePathRegistryTestsBase::RunSerializedPathIndexTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ClassPath("/me@fortnite.com/Class");
	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	FRegistryBuilder Saved(TEXT("me@fortnite.com-PackageA"));
	Saved.RegisterPath({ .Path { Module }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { ClassPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { FunctionPath }, .Parent { ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });

	// Build the stable index space the VM objects reference, then capture the function's index.
	Saved.BuildSerializedPaths();
	const int32 FunctionIndex = Saved.GetSerializedPathIndex(FunctionPath);
	TestTrue(TEXT("Function path has a serialized blob index"), FunctionIndex != INDEX_NONE);

	// The index must resolve on the saving side too (no serialization round-trip), which is the uncooked/live-compile
	// case where the payload is built but never serialized.
	TestEqual(TEXT("Committed path resolves after BuildSerializedPaths (live/uncooked case)"), Saved.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());

	// Round-trip the builder through a memory archive, carrying custom versions the package linker embeds.
	TArray<uint8> Buffer;
	FCustomVersionContainer WrittenVersions;
	{
		FMemoryWriter Writer(Buffer);
		Writer << Saved;
		WrittenVersions = Writer.GetCustomVersions();
	}

	FRegistryBuilder Loaded;
	{
		FMemoryReader Reader(Buffer);
		Reader.SetCustomVersions(WrittenVersions);
		Reader << Loaded;
	}

	// The index recorded on the saving side resolves back to the original path on the loaded side.
	const FWeakVersePath Resolved = Loaded.GetCommittedPath(FunctionIndex);
	TestEqual(TEXT("Committed path resolves to the original function path"), Resolved, FunctionPath.ToWeak());

	// A path the builder never registered has no index, which a pathless VM object (anonymous/lambda) records.
	const FStrongVersePath Unregistered("/me@fortnite.com/DoesNotExist");
	TestTrue(TEXT("Unregistered path has no serialized index"), Saved.GetSerializedPathIndex(Unregistered) == INDEX_NONE);

	// An invalid / out-of-range index resolves to an invalid (empty) handle rather than crashing.
	TestFalse(TEXT("INDEX_NONE resolves to an invalid handle"), Loaded.GetCommittedPath(INDEX_NONE).IsValidHandle());
	TestFalse(TEXT("Out-of-range index resolves to an invalid handle"), Loaded.GetCommittedPath(Loaded.Num() + 100).IsValidHandle());

	// UVersePathRegistryPayload::Serialize calls Builder.ResetAfterLoad() on load after registering its paths. The committed
	// paths must survive that so a loaded VM object can still resolve the index it recorded at cook time.
	Loaded.ResetAfterLoad();
	TestEqual(TEXT("Committed path still resolves after ResetAfterLoad()"), Loaded.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());
}

// Blob indices are assigned in registration order and must stay stable as new paths are appended later (e.g. prefab
// paths registered during link). An already-assigned index must never move when more paths are added, so a VM object
// can record its index at creation and have it survive later appends.
void FVersePathRegistryTestsBase::RunSerializedPathStabilityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ClassPath("/me@fortnite.com/Class");
	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	FRegistryBuilder Builder(TEXT("me@fortnite.com-PackageA"));
	Builder.RegisterPath({ .Path { Module }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { ClassPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { FunctionPath }, .Parent { ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Builder.BuildSerializedPaths();

	const int32 ModuleIndex = Builder.GetSerializedPathIndex(Module);
	const int32 ClassIndex = Builder.GetSerializedPathIndex(ClassPath);
	const int32 FunctionIndex = Builder.GetSerializedPathIndex(FunctionPath);
	TestTrue(TEXT("Function has an index before the append"), FunctionIndex != INDEX_NONE);

	// Append more paths (simulating prefab paths registered during link) and rebuild.
	const FStrongVersePath LatePath("/me@fortnite.com/Class/LateData");
	const FStrongVersePath LateModule("/me@fortnite.com/LateModule");
	Builder.RegisterPath({ .Path { LatePath }, .Parent { ClassPath }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { LateModule }, .Parent { Module }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.BuildSerializedPaths();

	// The originally-assigned indices must be unchanged by the append.
	TestEqual(TEXT("Module index stable after append"), Builder.GetSerializedPathIndex(Module), ModuleIndex);
	TestEqual(TEXT("Class index stable after append"), Builder.GetSerializedPathIndex(ClassPath), ClassIndex);
	TestEqual(TEXT("Function index stable after append"), Builder.GetSerializedPathIndex(FunctionPath), FunctionIndex);

	// And the originally-indexed paths still resolve to the same paths.
	TestEqual(TEXT("Function index still resolves to the function path"), Builder.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());
}

// Confirms we can roundtrip serialized builders which need to maintain registration order since that is used
// for path lookups by serialized index,
void FVersePathRegistryTestsBase::RunSerializedPathLoadResaveTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ClassPath("/me@fortnite.com/Class");
	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	// Round-trips a builder through a memory archive, carrying the custom versions the package linker embeds.
	const auto RoundTrip = [](FRegistryBuilder& In) -> FRegistryBuilder
	{
		TArray<uint8> Buffer;
		FCustomVersionContainer WrittenVersions;
		{
			FMemoryWriter Writer(Buffer);
			Writer << In;
			WrittenVersions = Writer.GetCustomVersions();
		}

		FRegistryBuilder Out;
		FMemoryReader Reader(Buffer);
		Reader.SetCustomVersions(WrittenVersions);
		Reader << Out;
		return Out;
	};

	FRegistryBuilder Saved(TEXT("me@fortnite.com-PackageA"));
	Saved.RegisterPath({ .Path { Module }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { ClassPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { FunctionPath }, .Parent { ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Saved.BuildSerializedPaths();
	const int32 FunctionIndex = Saved.GetSerializedPathIndex(FunctionPath);
	TestTrue(TEXT("Function path has a serialized blob index"), FunctionIndex != INDEX_NONE);

	// First round-trip simulates cook -> load.
	FRegistryBuilder Loaded = RoundTrip(Saved);
	TestEqual(TEXT("Loaded builder keeps all paths"), Loaded.Num(), Saved.Num());

	// The loaded builder must report every path in registration order so a re-save does not drop anything.
	TestEqual(TEXT("Loaded builder rebuilds registration order"), Loaded.GetPathDescsInRegistrationOrder().Num(), Loaded.Num());

	// Re-serializing the loaded builder (editor re-save / incremental cook) must preserve all paths and keep the
	// originally-assigned blob index resolving to the same path.
	FRegistryBuilder Reloaded = RoundTrip(Loaded);
	TestEqual(TEXT("Re-saved loaded builder keeps all paths"), Reloaded.Num(), Saved.Num());
	TestEqual(TEXT("Function index still resolves after a load->save->load round-trip"), Reloaded.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());
}

// Mirror Solaris compilation where we might populate a builder, publish builder indices into VM objects and then append new paths to the builder (e.g. generated prefabs).
// We want to ensure all published indices for the builder remain valid otherwise we might silently mismatch paths for VM objects.
void FVersePathRegistryTestsBase::RunSerializedPathOverwriteStabilityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ClassPath("/me@fortnite.com/Class");
	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	FRegistryBuilder Builder(TEXT("me@fortnite.com-PackageA"));
	Builder.RegisterPath({ .Path { Module }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { ClassPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { FunctionPath }, .Parent { ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Builder.BuildSerializedPaths();

	const int32 FunctionIndex = Builder.GetSerializedPathIndex(FunctionPath);
	TestTrue(TEXT("Function has an index before the overwrite"), FunctionIndex != INDEX_NONE);

	// Register a brand-new superclass, then overwrite the existing class descriptor so it references that superclass.
	// Before the fix, rebuilding inserted the superclass into the blob ahead of the function and shifted its index.
	const FStrongVersePath SuperPath("/me@fortnite.com/Super");
	Builder.RegisterPath({ .Path { SuperPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { ClassPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ClassSuper { SuperPath } });
	Builder.BuildSerializedPaths();

	// The function's published index must be unchanged and still resolve to the function path.
	TestEqual(TEXT("Function index stable after overwriting an earlier descriptor"), Builder.GetSerializedPathIndex(FunctionPath), FunctionIndex);
	TestEqual(TEXT("Function index still resolves to the function path after the overwrite"), Builder.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());
}

// Resetting a builder must also clear the serialized-index cache, otherwise GetSerializedPathIndex keeps returning indices for paths that are no longer registered.
void FVersePathRegistryTestsBase::RunSerializedPathResetClearsCacheTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	FRegistryBuilder Builder(TEXT("me@fortnite.com-PackageA"));
	Builder.RegisterPath({ .Path { FunctionPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Builder.BuildSerializedPaths();
	TestTrue(TEXT("Path has an index after BuildSerializedPaths"), Builder.GetSerializedPathIndex(FunctionPath) != INDEX_NONE);

	Builder.Empty();
	TestTrue(TEXT("Serialized index cleared after Empty()"), Builder.GetSerializedPathIndex(FunctionPath) == INDEX_NONE);

	// ResetAfterLoad must likewise clear the cache (it keeps CommittedPaths, but not the path->index lookup).
	Builder.RegisterPath({ .Path { FunctionPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Builder.BuildSerializedPaths();
	Builder.ResetAfterLoad();
	TestTrue(TEXT("Serialized index cleared after ResetAfterLoad()"), Builder.GetSerializedPathIndex(FunctionPath) == INDEX_NONE);
}

TEST_CASE("VersePathRegistry::Builder", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunBuilderTests();
}

TEST_CASE("VersePathRegistry::Accessibility", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunAccessibilityTests();
}

TEST_CASE("VersePathRegistry::DerivedDataParity", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunDerivedDataParityTests();
}

TEST_CASE("VersePathRegistry::ScopedAncestorParity", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunScopedAncestorParityTests();
}


TEST_CASE("VersePathRegistry::SharedPathAcrossBuilders", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSharedPathAcrossBuildersTests();
}

TEST_CASE("VersePathRegistry::EpicInternalScope", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEpicInternalScopeTests();
}

TEST_CASE("VersePathRegistry::RunArchiveSerialization", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunArchiveSerializationTests();
}

TEST_CASE("VersePathRegistry::BatchAppendDependencyOrder", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunBatchAppendDependencyOrderTests();
}

TEST_CASE("VersePathRegistry::SharedModuleReferenceCounting", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSharedModuleReferenceCountingTests();
}

TEST_CASE("VersePathRegistry::PathKindChangeOnReRegistration", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunPathKindChangeOnReRegistrationTests();
}

TEST_CASE("VersePathRegistry::RegisterUnregister", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunRegisterUnregisterTests();
}

TEST_CASE("VersePathRegistry::EditorIgnoreAccessSpecifiers", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEditorIgnoreAccessSpecifiersTests();
}

TEST_CASE("VersePathRegistry::SerializedPathIndex", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathIndexTests();
}

TEST_CASE("VersePathRegistry::SerializedPathStability", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathStabilityTests();
}

TEST_CASE("VersePathRegistry::SerializedPathLoadResave", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathLoadResaveTests();
}

TEST_CASE("VersePathRegistry::SerializedPathOverwriteStability", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathOverwriteStabilityTests();
}

TEST_CASE("VersePathRegistry::SerializedPathResetClearsCache", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathResetClearsCacheTests();
}
