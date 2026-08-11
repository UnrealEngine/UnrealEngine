// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Misc/VersePath.h"
#include "Templates/Tuple.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#include "TestCommon/Expectations.h"
#include "TestHarness.h"

using EAccess = EVerseAccessLevel;

// Non-anonymous name so this fixture can be a friend of the VersePathRegistry internals
// (see the friend declarations in Verse/VersePathRegistry.h) without exposing them to users.
// TestTrue/TestFalse/TestEqual below resolve to the free helpers in TestCommon/Expectations.h.
class FVersePathRegistryTestsBase
{
public:

	void VerifyAppendEvents(const UE::VersePathRegistry::FVersePathRegistry& Registry, const UE::VersePathRegistry::FRegistryEvents& Events,
		const TArrayView<const UE::Core::FWeakVersePath> PathsToAdd, const TArrayView<const UE::Core::FWeakVersePath> PathsToRemove = {}, const TArrayView<const UE::Core::FWeakVersePath> PathsToUpdate = {},
		const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToRemove = {}, const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToUpdate = {});

	void RunBuilderTests();
	void RunAccessibilityTests();
	void RunEpicInternalScopeTests();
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
			Registry.Append(PackageABuilder, &Events);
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
			Registry.Append(PackageABuilder, &Events);
			VerifyBuilderPathsAreRegistered(Registry, PackageABuilder);
			TestEqual(TEXT("Expected to have the exact same number of paths registered as the builder."), Registry.Num(), PackageABuilder.Num());
		}
	}

	// Appending two package builders in different orders shouldn't matter when rebuilding a registry from builders
	{
		FRegistryEvents Events;
		FVersePathRegistry RegistryAThenB;
		{
			RegistryAThenB.Append(PackageABuilder, &Events);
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
			RegistryAThenB.Append(PackageBBuilder, &Events);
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
			RegistryBThenA.Append(PackageBBuilder, &Events);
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
			RegistryBThenA.Append(PackageABuilder, &Events);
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

			Registry.Append(RegistryBuilder);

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
		Registry.Append(Content);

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
		Registry.Append(Content);

		TestFalse(TEXT("Root not flagged without a declaration"), HasFlag(Registry, RootPath));
		TestFalse(TEXT("Nested class not flagged without a declaration"), HasFlag(Registry, NestedClassPath));
		TestFalse(TEXT("EpicInternal denied without a declaration"), Registry.CanRead(NestedModulePath, NestedClassPath));
	}

	// Two packages share the root: rows from both packages are flagged
	{
		FVersePathRegistry Registry;
		Registry.DeclareEpicInternalCapableRoot(RootPath);
		FRegistryBuilder Assets = MakeAssetsBuilder();
		Registry.Append(Assets);

		TestTrue(TEXT("Shared root is flagged"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Sibling package's module is flagged"), HasFlag(Registry, AssetsModulePath));
		TestTrue(TEXT("Sibling package's EpicInternal data readable from under the root"), Registry.CanRead(AssetsModulePath, AssetsDataPath));

		FRegistryBuilder Content = MakeContentBuilder();
		Registry.Append(Content);
		TestTrue(TEXT("Shared root stays flagged"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Content package rows are flagged"), HasFlag(Registry, NestedClassPath));
	}

	// Declaring after the rows exist does not update them
	{
		FVersePathRegistry Registry;
		FRegistryBuilder Content = MakeContentBuilder();
		Registry.Append(Content);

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
		Registry.Append(Content);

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
			Registry.Append(Content);
		}
		const FPathHandle RootHandleBefore = Registry.FindPath(RootPath);

		{
			FRegistryBuilder Content = MakeContentBuilder();
			Registry.Append(Content);
		}

		TestTrue(TEXT("Root stays flagged across a re-append"), HasFlag(Registry, RootPath));
		TestTrue(TEXT("Re-created class row is flagged"), HasFlag(Registry, NestedClassPath));
		TestEqual(TEXT("Surviving module row keeps its handle"), Registry.FindPath(RootPath), RootHandleBefore);
		TestTrue(TEXT("EpicInternal still readable after the re-append"), Registry.CanRead(NestedModulePath, NestedClassPath));
	}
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

TEST_CASE("VersePathRegistry::EpicInternalScopeTests", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEpicInternalScopeTests();
}