// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS
#include "Verse/VersePathRegistry.h"

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Misc/AutomationTest.h"

// Used to iterate quickly so we can swap multiple tests to run as smoke tests
static constexpr EAutomationTestFlags TestFilter = EAutomationTestFlags::EngineFilter;

// Gives simple means to break immediately when tests fail
class FVersePathRegistryTestsBase : public FAutomationTestBase
{
public:
	FVersePathRegistryTestsBase(const FString& InName, const bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

	virtual void AddError(const FString& InError, int32 StackOffset) override
	{
		FAutomationTestBase::AddError(InError, StackOffset);
	}
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FVersePathRegistryBuilderTests, FVersePathRegistryTestsBase, "System.AssetRegistry.VersePathRegistry.Builder",
	EAutomationTestFlags_ApplicationContextMask | TestFilter);

bool FVersePathRegistryBuilderTests::RunTest(const FString& Parameters)
{
	using namespace UE::VersePathRegistry;
	struct FPathArgs
	{
		FStringView Path;
		EPathKind Kind;
		EAccess ReadAccess;
		FPathHandle Parent = FPathHandle::Null;
		FPathHandle ClassSuper = FPathHandle::Null;
		TArrayView<FPathHandle> Interfaces = {};
		EFlags Flags = EFlags::None;
		TArrayView<FPathHandle> ReadScopeAccessPaths = {};
	};

	// To consider: may make sense to move something like this into the Builder API directly so usage of the builder
	// is more controlled and more easily identifies if someone accidentally pushes in invalid FPathData state.
	auto RegisterPath = [this](const FVersePathRegistry& Registry, FRegistryBuilder& Builder, FPathArgs&& Args)
		{
			bool bAlreadyExists = false;
			FPathHandle Handle;
			if (Args.Parent.IsNull())
			{
				Handle = Builder.FindOrAddRootPath(Args.Path, &bAlreadyExists);
			}
			else if (!Args.Parent.IsBuilderHandle())
			{
				// If the parent is external, then still make this node a root, 
				// as it implies a change to an external subtree
				FPathData RegistryParent;
				ensureMsgf(Registry.TryGetPathData(Args.Parent, RegistryParent), TEXT("If we are referring to a handle external to the builder then we must be certain it exists in the registry."));
				Handle = Builder.FindOrAddRootPath(Args.Path, &bAlreadyExists);
			}
			else
			{
				Handle = Builder.FindOrAddPath(Args.Path, &bAlreadyExists);
			}
			TestFalse(TEXT("The test harness should only ever be registering new paths"), bAlreadyExists);
			TestNotEqual(TEXT("Expected a valid PathHandle for registed path"), Handle, FPathHandle::Null);

			FPathData& Data = Builder.GetPathDataForWrite(Handle);
			Data.Path = Args.Path;
			Data.Kind = Args.Kind;
			Data.ReadAccess = Args.ReadAccess;
			Data.Parent = Args.Parent;

			if (Data.Parent.IsBuilderHandle())
			{
				Builder.AddChild(Data.Parent, Handle);
			}

			check(Args.Interfaces.IsEmpty() || (Args.Kind == EPathKind::Class || Args.Kind == EPathKind::Interface));
			Data.Interfaces = MoveTemp(Args.Interfaces);

			check(!Args.ReadScopeAccessPaths.IsEmpty() || Args.ReadAccess != EAccess::Scoped);
			Data.ClassSuper = Args.ClassSuper;
			Data.ReadScopeAccessPaths = MoveTemp(Args.ReadScopeAccessPaths);
			Data.Flags = Args.Flags;
			return Handle;
		};

	auto VerifyAppendedData = [this](FVersePathRegistry& Registry, FRegistryBuilder& RegistryBuilder)
		{
			TestGreaterEqual(TEXT("Appended to registry should have at least as many paths as we appended"), Registry.Num(), RegistryBuilder.Num());
			for (int32 i = 0; i < RegistryBuilder.Registry.PathDatas.Num(); ++i)
			{
				if (i == 0)
				{
					// Reserved as invalid path data
					continue;
				}
				const FPathData& BuilderPathData = RegistryBuilder.Registry.PathDatas[i];
				TestNotEqual("PathData should never be EPathKind::Unknown", BuilderPathData.Kind, EPathKind::Unknown);

				FPathHandle RegistryPathHandle = Registry.FindPath(BuilderPathData.Path);
				TestNotEqual(TEXT("Expect to find appended path data by path"), RegistryPathHandle, FPathHandle::Null);
				FPathData RegistryPathData;
				TestTrue(TEXT("Expect to be able to find PathData for appended paths"), Registry.TryGetPathData(RegistryPathHandle, RegistryPathData));

				TestEqual(TEXT("PathData::Path should match"), RegistryPathData.Path, BuilderPathData.Path);
				TestEqual(TEXT("PathData::Access should match"), RegistryPathData.ReadAccess, BuilderPathData.ReadAccess);
				TestEqual(TEXT("PathData::Kind should match"), RegistryPathData.Kind, BuilderPathData.Kind);
				TestEqual(TEXT("PathData::Flags should match"), RegistryPathData.Flags, BuilderPathData.Flags);

				if (TestEqual(TEXT("PathData::Parent's nullness should match"),
					!BuilderPathData.Parent.IsNull(), !RegistryPathData.Parent.IsNull())
					&& !RegistryPathData.Parent.IsNull())
				{
					if (BuilderPathData.Parent.IsBuilderHandle())
					{
						FPathData RegistryParent;
						const FPathData& BuilderParent = RegistryBuilder.GetPathData(BuilderPathData.Parent);
						TestTrue(TEXT("Expect to find Parent from Registry"), Registry.TryGetPathData(RegistryPathData.Parent, RegistryParent));
						TestEqual(TEXT("Parent's Path should match"), RegistryParent.Path, BuilderParent.Path);
					}
					else
					{
						TestEqual(TEXT("Parent handle should match identically when using an external handle"), BuilderPathData.Parent, RegistryPathData.Parent);
					}
				}

				if (TestEqual(TEXT("PathData::UnionHandle's nullness should match"),
					!BuilderPathData.ClassSuper.IsNull(), !RegistryPathData.ClassSuper.IsNull())
					&& !RegistryPathData.ClassSuper.IsNull())
				{
					if (BuilderPathData.ClassSuper.IsBuilderHandle())
					{
						FPathData RegistryClassSuper;
						const FPathData& BuilderClassSuper = RegistryBuilder.GetPathData(BuilderPathData.ClassSuper);
						TestTrue(TEXT("Expect to find ClassSuper from Registry"), Registry.TryGetPathData(RegistryPathData.ClassSuper, RegistryClassSuper));
						TestEqual(TEXT("Class Super's Path should match"), RegistryClassSuper.Path, BuilderClassSuper.Path);
					}
					else
					{
						TestEqual(TEXT("ClassSuper handle should match identically when using an external handle"), BuilderPathData.ClassSuper, RegistryPathData.ClassSuper);
					}
				}

				if (TestEqual(TEXT("PathData::Interface.Num() should match"), RegistryPathData.Interfaces.Num(), BuilderPathData.Interfaces.Num()))
				{
					for (FPathHandle BuilderInterfaceHandle : BuilderPathData.Interfaces)
					{
						if (BuilderInterfaceHandle.IsBuilderHandle())
						{
							const FPathData& BuilderInterface = RegistryBuilder.GetPathData(BuilderInterfaceHandle);
							FPathHandle RegistryInterfaceHandle = Registry.FindPath(BuilderInterface.Path);
							TestTrue(TEXT("Expect to be able to find Interface handle"), RegistryPathData.Interfaces.Contains(RegistryInterfaceHandle));
						}
						else
						{
							TestTrue(TEXT("Interface handle should match identically when using an external handle"), RegistryPathData.Interfaces.Contains(BuilderInterfaceHandle));
						}
					}
				}

				if (TestEqual(TEXT("PathData::ScopeAccessPaths.Num() should match"), RegistryPathData.ReadScopeAccessPaths.Num(), BuilderPathData.ReadScopeAccessPaths.Num()))
				{
					for (const FPathHandle BuilderScopeAccessHandle : BuilderPathData.ReadScopeAccessPaths)
					{
						if (BuilderScopeAccessHandle.IsBuilderHandle())
						{
							const FPathData& BuilderScopeAccess = RegistryBuilder.GetPathData(BuilderScopeAccessHandle);
							FPathHandle RegistryScopeAccessHandle = Registry.FindPath(BuilderScopeAccess.Path);
							TestTrue(TEXT("Expect to be able to find ScopeAccessPaths handle"), RegistryPathData.ReadScopeAccessPaths.Contains(RegistryScopeAccessHandle));
						}
						else
						{
							TestTrue(TEXT("ScopeAccessPaths handle should match identically when using an external handle"), RegistryPathData.ReadScopeAccessPaths.Contains(BuilderScopeAccessHandle));
						}
					}
				}
			}
		};

	auto VerifyAppendEvents = [this](const FVersePathRegistry& Registry, const FRegistryEvents& Events,
		const TArrayView<const FStringView> PathsToAdd, const TArrayView<const FStringView> PathsToRemove = {}, const TArrayView<const FStringView> PathsToUpdate = {},
		const TArrayView<FPathHandle> PathHandlesToRemove = {}, const TArrayView<FPathHandle> PathHandlesToUpdate = {})
		{
			TestEqual(TEXT("Expected added path events"), Events.AddedPaths.Num(), PathsToAdd.Num());
			for (FPathHandle AddedPathHandle : Events.AddedPaths)
			{
				FPathData AddedPath;
				TestTrue(TEXT("Added handles should be valid"), Registry.IsValidHandle(AddedPathHandle));
				TestTrue(TEXT("Expect to be able to find added path data by event path handle"), Registry.TryGetPathData(AddedPathHandle, AddedPath));
				TestTrue(TEXT("Expect added path data to match something that was added via builder"), PathsToAdd.Contains(AddedPath.Path));
			}
			TestEqual(TEXT("Expected removed path events"), Events.RemovedPaths.Num(), PathsToRemove.Num());
			for (FPathHandle RemovedPathHandle : Events.RemovedPaths)
			{
				FPathData RemovedPath;
				TestTrue(TEXT("Expected to be able to find removed handle from registry"), PathHandlesToRemove.Contains(RemovedPathHandle));
				TestFalse(TEXT("Removed handles should not be valid"), Registry.IsValidHandle(RemovedPathHandle));
				TestFalse(TEXT("Expect to not be able to find a removed path data by event path handle"), Registry.TryGetPathData(RemovedPathHandle, RemovedPath));
			}
			TestEqual(TEXT("Expected updated path events"), Events.UpdatedPaths.Num(), PathsToUpdate.Num());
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
		};

	{
		FRegistryEvents Events;
		FVersePathRegistry Registry;
		{
			const TCHAR* ModulePath = TEXT("/Verse.org/Module");
			const TCHAR* ModuleParentClassPath = TEXT("/Verse.org/Module/ParentClass");
			const TCHAR* ModuleChildClassPath = TEXT("/Verse.org/Module/ChildClass");
			const TCHAR* NestedModulePath = TEXT("/Verse.org/Module/NestedModule");
			const TCHAR* NestedModuleParentClassPath = TEXT("/Verse.org/Module/NestedModule/ParentClass");
			const TCHAR* NestedModuleChildClassPath = TEXT("/Verse.org/Module/NestedModule/ChildClass");
			const TCHAR* OtherModulePath = TEXT("/Verse.org/OtherModule");
			const TCHAR* OtherModuleParentClassPath = TEXT("/Verse.org/OtherModule/ParentClass");
			const TCHAR* OtherModuleChildClassPath = TEXT("/Verse.org/OtherModule/ChildClass");
			const TCHAR* OtherNestedModuleToUpdatePath = TEXT("/Verse.org/OtherModule/ModuleToUpdate");
			const TCHAR* OtherNestedModuleClassToRemovePath = TEXT("/Verse.org/OtherModule/ModuleToUpdate/ClassToRemove");

			// Add to an empty registry
			{
				TArray<const FStringView> PathsToAdd = { ModulePath, ModuleParentClassPath, ModuleChildClassPath,
				NestedModulePath, NestedModuleParentClassPath, NestedModuleChildClassPath };

				FRegistryBuilder RegistryBuilder;
				FPathHandle Module = RegisterPath(Registry, RegistryBuilder, { .Path = ModulePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				FPathHandle ModuleParentClass = RegisterPath(Registry, RegistryBuilder, { .Path = ModuleParentClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = Module });
				RegisterPath(Registry, RegistryBuilder, { .Path = ModuleChildClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = Module, .ClassSuper = ModuleParentClass });

				FPathHandle NestedModule = RegisterPath(Registry, RegistryBuilder, { .Path = NestedModulePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public, .Parent = Module });
				FPathHandle NestedParentClass = RegisterPath(Registry, RegistryBuilder, { .Path = NestedModuleParentClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = NestedModule });
				RegisterPath(Registry, RegistryBuilder, { .Path = NestedModuleChildClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = NestedModule, .ClassSuper = NestedParentClass });

				TestEqual(TEXT("Empty registry should have no paths"), Registry.Num(), 0);
				for (FStringView PathToAdd : PathsToAdd)
				{
					TestEqual(TEXT("Expect to not find path in empty registry"), Registry.FindPath(PathToAdd), FPathHandle::Null);
				}

				Events.Reset();
				Registry.Append(RegistryBuilder, &Events);

				VerifyAppendedData(Registry, RegistryBuilder);
				VerifyAppendEvents(Registry, Events, PathsToAdd);
			}

			// Add to existing registry only new paths and confirm no mutations
			{
				TArray<const FStringView> PathsToAdd =
				{ OtherModulePath, OtherModuleParentClassPath, OtherNestedModuleToUpdatePath, OtherNestedModuleClassToRemovePath };

				FRegistryBuilder RegistryBuilder;
				FPathHandle OtherModule = RegisterPath(Registry, RegistryBuilder, { .Path = OtherModulePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				RegisterPath(Registry, RegistryBuilder, { .Path = OtherModuleParentClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = OtherModule });
				FPathHandle NestedModuleToUpdate = RegisterPath(Registry, RegistryBuilder, { .Path = OtherNestedModuleToUpdatePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public, .Parent = OtherModule });
				RegisterPath(Registry, RegistryBuilder, { .Path = OtherNestedModuleClassToRemovePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = NestedModuleToUpdate });

				TestNotEqual(TEXT("Registry should have paths from previous append"), Registry.Num(), 0);
				for (FStringView PathToAdd : PathsToAdd)
				{
					TestEqual(TEXT("Expect to not find path in empty registry"), Registry.FindPath(PathToAdd), FPathHandle::Null);
				}

				Events.Reset();
				Registry.Append(RegistryBuilder, &Events);

				VerifyAppendedData(Registry, RegistryBuilder);
				VerifyAppendEvents(Registry, Events, PathsToAdd);
			}

			// Mutate existing paths
			// - Adds new parent and child classes to existing modules
			// - Adds new new child class to existing parent in existing module
			// - Adds new nested module and parent and child class within an existing module
			// - Add new global module and data member
			{
				// Adding /Verse.org/Module will trim everything underneath it if not re-added to the builder
				const TCHAR* NewModuleParentClassPath = TEXT("/Verse.org/Module/NewParentClass");
				const TCHAR* NewModuleChildClassPath = TEXT("/Verse.org/Module/NewChildClass");
				const TCHAR* NewOtherModuleChildClassPath = TEXT("/Verse.org/OtherModule/OtherChildClass");
				const TCHAR* NewOtherNestedModulePath = TEXT("/Verse.org/OtherModule/OtherNestedModule");
				const TCHAR* NewOtherNestedParentClassPath = TEXT("/Verse.org/OtherModule/OtherNestedModule/ParentClass");
				const TCHAR* NewOtherNestedChildClassPath = TEXT("/Verse.org/OtherModule/OtherNestedModule/ChildClass");
				const TCHAR* NewClassUnderUpdatedModulePath = TEXT("/Verse.org/OtherModule/ModuleToUpdate/NewClass");
				const TCHAR* NewGlobalModulePath = TEXT("/Verse.org/Globals");
				const TCHAR* NewGlobalModuleDataPath = TEXT("/Verse.org/Globals/GlobalData");

				TArray<const FStringView> PathsToUpdate = { OtherNestedModuleToUpdatePath };
				TArray<const FStringView> PathsToRemove = { OtherNestedModuleClassToRemovePath };
				TArray<const FStringView> PathsToAdd = { NewModuleParentClassPath, NewModuleChildClassPath, NewOtherModuleChildClassPath,
					NewOtherNestedModulePath, NewOtherNestedParentClassPath, NewOtherNestedChildClassPath, NewGlobalModulePath,
					NewGlobalModuleDataPath, NewClassUnderUpdatedModulePath };

				// We have special cases marked below. In those cases we push non-builder handles into builder FPathData. This way we can create new paths with 
				// references to existing paths without causing the existing paths to be updated when appending.
				FRegistryBuilder RegistryBuilder;
				FPathHandle Module = Registry.FindPath(ModulePath); // special case, handle from registry mixed into builder
				FPathHandle NewModuleParentClass = RegisterPath(Registry, RegistryBuilder, { .Path = NewModuleParentClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = Module });
				FPathHandle NewModuleChildClass = RegisterPath(Registry, RegistryBuilder, { .Path = NewModuleChildClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = Module, .ClassSuper = NewModuleParentClass });
				FPathHandle OtherModule = Registry.FindPath(OtherModulePath); // special case, handle from registry mixed into builder
				FPathHandle OtherModuleParentClass = Registry.FindPath(OtherModuleParentClassPath); // special case, handle from registry mixed into builder

				// Update a module, but add in a new class. The updated module will cull all nodes under it causing a removal
				FPathHandle OtherNestedModuleToUpdate = RegisterPath(Registry, RegistryBuilder, { .Path = OtherNestedModuleToUpdatePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public, .Parent = Module });
				RegisterPath(Registry, RegistryBuilder, { .Path = NewClassUnderUpdatedModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = OtherNestedModuleToUpdate });

				FPathHandle NewOtherModuleOtherChildClass = RegisterPath(Registry, RegistryBuilder,
					{ .Path = NewOtherModuleChildClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = OtherModule,
					.ClassSuper = OtherModuleParentClass // special case, handle from registry mixed into builder (OtherModule and OtherModuleParentClass)
					});

				FPathHandle NewOtherNestedModule = RegisterPath(Registry, RegistryBuilder, { .Path = NewOtherNestedModulePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public, .Parent = OtherModule });
				FPathHandle NewOtherModuleParentClass = RegisterPath(Registry, RegistryBuilder, { .Path = NewOtherNestedParentClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = NewOtherNestedModule });
				RegisterPath(Registry, RegistryBuilder, { .Path = NewOtherNestedChildClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = NewOtherNestedModule, .ClassSuper = NewOtherModuleParentClass });
				FPathHandle NewGlobalModule = RegisterPath(Registry, RegistryBuilder, { .Path = NewGlobalModulePath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				RegisterPath(Registry, RegistryBuilder, { .Path = NewGlobalModuleDataPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .Parent = NewGlobalModule });


				TestNotEqual(TEXT("Registry should have paths from previous append"), Registry.Num(), 0);
				for (FStringView PathToAdd : PathsToAdd)
				{
					TestEqual(TEXT("Expect to not find path in empty registry"), Registry.FindPath(PathToAdd), FPathHandle::Null);
				}
				TArray<FPathHandle> PathHandlesToBeRemoved;
				PathHandlesToBeRemoved.Reserve(PathsToRemove.Num());
				for (FStringView PathToRemove : PathsToRemove)
				{
					PathHandlesToBeRemoved.Add(Registry.FindPath(PathToRemove));
					TestNotEqual(TEXT("Expected to find path to remove in registry"), PathHandlesToBeRemoved.Last(), FPathHandle::Null);
				}
				TArray<FPathHandle> PathHandlesToBeUpdated;
				PathHandlesToBeUpdated.Reserve(PathsToUpdate.Num());
				for (FStringView PathToUpdate : PathsToUpdate)
				{
					PathHandlesToBeUpdated.Add(Registry.FindPath(PathToUpdate));
					TestNotEqual(TEXT("Expected to find path to remove in registry"), PathHandlesToBeUpdated.Last(), FPathHandle::Null);
				}

				Events.Reset();
				Registry.Append(RegistryBuilder, &Events);

				VerifyAppendedData(Registry, RegistryBuilder);
				VerifyAppendEvents(Registry, Events, PathsToAdd, PathsToRemove, PathsToUpdate, PathHandlesToBeRemoved, PathHandlesToBeUpdated);
			}
		}
	}

	// Confirm we can append to the registry when we have FPathData that refer to 
	{
		FVersePathRegistry Registry;

		const TCHAR* ModuleAPath = TEXT("/Verse.org/ModuleA");
		const TCHAR* ModuleAParentClassPath = TEXT("/Verse.org/ModuleA/ParentClass");
		const TCHAR* ModuleBPath = TEXT("/Verse.org/ModuleB");
		const TCHAR* ModuleBChildClassPath = TEXT("/Verse.org/ModuleB/ChildClass");

		FRegistryBuilder RegistryBuilder;
		// Register the child class's root first so when we append, we will deal with all paths here first and see the internal reference to 
		// the child class's parent which we won't have processed yet. Confirms that the Registry.Append function can properly handle fixing up
		// internal references that appear in an order that doesn't match root subtree iteration order.
		FPathHandle ModuleB = RegisterPath(Registry, RegistryBuilder, { .Path = ModuleBPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		FPathHandle ModuleA = RegisterPath(Registry, RegistryBuilder, { .Path = ModuleAPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		FPathHandle ParentClass = RegisterPath(Registry, RegistryBuilder, { .Path = ModuleAParentClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = ModuleA });
		RegisterPath(Registry, RegistryBuilder, { .Path = ModuleBChildClassPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Parent = ModuleB, .ClassSuper = ParentClass });

		Registry.Append(RegistryBuilder);

		VerifyAppendedData(Registry, RegistryBuilder);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FVersePathRegistryAccessibilityTests, FVersePathRegistryTestsBase, "System.AssetRegistry.VersePathRegistry.Accessibility",
	EAutomationTestFlags_ApplicationContextMask | TestFilter);

bool FVersePathRegistryAccessibilityTests::RunTest(const FString& Parameters)
{
	using namespace UE::VersePathRegistry;
	struct FAccessibilityTestCase
	{
		struct FTest
		{
			FString Context;
			FString Target;
			TOptional<bool> bCanRead;
			TOptional<bool> bCanWrite;
			TOptional<bool> bCanConstruct;
		};
		struct FTestPathData
		{
			FString Path;
			FString Parent;
			EPathKind Kind;
			EAccess ReadAccess = EAccess::Private; // ReadAccess when IsVar(), otherwise ReadWrite
			EAccess WriteAccess = EAccess::Private;
			EAccess ConstructorAccess = EAccess::Private;
			TArray<FString> ReadScopeAccessPaths;
			TArray<FString> WriteScopeAccessPaths;
			TArray<FString> ConstructorScopeAccessPaths;
			FString ClassSuper;
			FString TypeAliasTarget;
			TArray<FString> Interfaces;
			EFlags Flags;
		};
		TArray<FTestPathData> RegisteredPaths;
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
					{ .Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
					{ .Path = TEXT("/Verse.org/A/myMember"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Public },
					{ .Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
					{ .Path = TEXT("/Verse.org/B/myFunction"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
				},
				.Tests =
				{
					{ .Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
					{ .Context = TEXT("/Verse.org/B/myFunction"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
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
				{.Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal  },
				{.Path = TEXT("/Verse.org/A/myMember"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Private  },
				{.Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper = TEXT("/Verse.org/A"), },
				{.Path = TEXT("/Verse.org/B/myFunction"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/myFunction"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = false },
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
				{.Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/A/myMember"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{.Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper = TEXT("/Verse.org/A"),  },
				{.Path = TEXT("/Verse.org/B/myFunction"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/myFunction"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = false },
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
				{.Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/A/myFunction"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Private },
				{.Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper = TEXT("/Verse.org/A"), },
				{.Path = TEXT("/Verse.org/B/myFunction"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/myFunction"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/myFunction"), .Target = TEXT("/Verse.org/A/myFunction"), .bCanRead = false },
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
				{.Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/A/myMember"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Protected },
				{.Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper = TEXT("/Verse.org/A"),  },
				{.Path = TEXT("/Verse.org/B/myFunction"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/myFunction"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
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
		        { .Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
		        { .Path = TEXT("/Verse.org/A/myMember"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Protected },
		        { .Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path = TEXT("/Verse.org/B/myFunction"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		    },
		    .Tests = 
		    {
		        { .Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = true },
		        { .Context = TEXT("/Verse.org/B/myFunction"), .Target = TEXT("/Verse.org/A/myMember"), .bCanRead = false },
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal,  },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal},
				{.Path = TEXT("/Verse.org/X/A/myMember"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/B"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, },
				{.Path = TEXT("/Verse.org/X/B/myFunction"), .Parent = TEXT("/Verse.org/X/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/X/A"), .Target = TEXT("/Verse.org/X/A/myMember"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/X/B/myFunction"), .Target = TEXT("/Verse.org/X/A/myMember"), .bCanRead = true },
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A/myMember"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B"), .Parent = TEXT("/Verse.org/Y"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B/myFunction"), .Parent = TEXT("/Verse.org/Y/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/Y"), .Target = TEXT("/Verse.org/Y/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/Y/B/myFunction"), .Target = TEXT("/Verse.org/X/A/myMember"), .bCanRead = false },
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A/myFunction"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/B"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper = TEXT("/Verse.org/X/A") },
				{.Path = TEXT("/Verse.org/X/B/myOtherFunction"), .Parent = TEXT("/Verse.org/X/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/X/B/myOtherFunction"), .Target = TEXT("/Verse.org/X/A/myFunction"), .bCanRead = true },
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
				{.Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/A/class_in_A"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/A/class_in_A/myB"), .Parent = TEXT("/Verse.org/A/class_in_A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{.Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/B/class_in_B"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths = {TEXT("/Verse.org/A")}},
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A/myB"), .Target = TEXT("/Verse.org/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A/myB"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/class_in_A/myB"), .bCanRead = false },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/A/class_in_A/myB"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A/myB"), .Target = TEXT("/Verse.org/A/class_in_A/myB"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B"), .Target = TEXT("/Verse.org/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/class_in_B"), .Target = TEXT("/Verse.org/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B"), .Target = TEXT("/Verse.org/B/class_in_B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/class_in_B"), .Target = TEXT("/Verse.org/B/class_in_B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/class_in_B"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/B/class_in_B"), .bCanRead = true }, // Only true because of scoping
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
				{.Path = TEXT("/Verse.org/A"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/A/class_in_A"), .Parent = TEXT("/Verse.org/A"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/A/class_in_A/myB"), .Parent = TEXT("/Verse.org/A/class_in_A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{.Path = TEXT("/Verse.org/B"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/B/class_in_B"), .Parent = TEXT("/Verse.org/B"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A/myB"), .Target = TEXT("/Verse.org/A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A/myB"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A"), .Target = TEXT("/Verse.org/A/class_in_A/myB"), .bCanRead = false },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/A/class_in_A/myB"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A/myB"), .Target = TEXT("/Verse.org/A/class_in_A/myB"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B"), .Target = TEXT("/Verse.org/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/class_in_B"), .Target = TEXT("/Verse.org/B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B"), .Target = TEXT("/Verse.org/B/class_in_B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/class_in_B"), .Target = TEXT("/Verse.org/B/class_in_B"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/B/class_in_B"), .Target = TEXT("/Verse.org/A/class_in_A"), .bCanRead = true },
				{.Context = TEXT("/Verse.org/A/class_in_A"), .Target = TEXT("/Verse.org/B/class_in_B"), .bCanRead = false }, // Now false as class_in_b is internal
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/foo"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = true },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Private, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/foo"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = false },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Private, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/foo"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				// Invalid (Won't compile / Registry Asserts). Write cannot be more visible than Read
				//{.Context = TEXT("/Verse.org/Module/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = false, .bCanWrite = false },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/foo"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = true },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Private, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/A/foo"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/A/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = true },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Protected, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/foo"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = false },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Protected, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/A/foo"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/A/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = true },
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
				{.Path = TEXT("/Verse.org/Module"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/Module/A/IntArray"), .Parent = TEXT("/Verse.org/Module/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Protected, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/Module/B"), .Parent = TEXT("/Verse.org/Module"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ClassSuper = TEXT("/Verse.org/Module/A") },
				{.Path = TEXT("/Verse.org/Module/B/foo"), .Parent = TEXT("/Verse.org/Module/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/Module/B/foo"), .Target = TEXT("/Verse.org/Module/A/IntArray"), .bCanRead = true, .bCanWrite = true },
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
				{.Path = TEXT("/Verse.org/ModuleA"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/ModuleA/A"), .Parent = TEXT("/Verse.org/ModuleA"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/ModuleA/A/IntArray"), .Parent = TEXT("/Verse.org/ModuleA/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Internal, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/ModuleB"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/ModuleB/foo"), .Parent = TEXT("/Verse.org/ModuleB"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/ModuleB/foo"), .Target = TEXT("/Verse.org/ModuleA/A/IntArray"), .bCanRead = true, .bCanWrite = false },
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
				{.Path = TEXT("/Verse.org/ModuleA"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/ModuleA/A"), .Parent = TEXT("/Verse.org/ModuleA"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/ModuleA/A/IntArray"), .Parent = TEXT("/Verse.org/ModuleA/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{.Path = TEXT("/Verse.org/ModuleB"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/ModuleB/foo"), .Parent = TEXT("/Verse.org/ModuleB"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				// Invalid (Won't compile / Registry Asserts). Write cannot be more visible than Read
				//{.Context = TEXT("/Verse.org/ModuleB/foo"), .Target = TEXT("/Verse.org/ModuleA/A/IntArray"), .bCanRead = false, .bCanWrite = false },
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Public },
				{.Path = TEXT("/Verse.org/X/A/myMember"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B"), .Parent = TEXT("/Verse.org/Y"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B/myFunction"), .Parent = TEXT("/Verse.org/Y/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true },
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/Y/B"), .bCanConstruct = false }, // Normal accessibility rules 
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/Y"), .bCanConstruct = false }, // Nonsensical
				{.Context = TEXT("/Verse.org/X/A/myMember"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true }, // Nonsensical. True because they share the same scope. Should we error users who give bad input?
				{.Context = TEXT("/Verse.org/Y/B"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true },
				{.Context = TEXT("/Verse.org/Y/B/myFunction"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true },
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A/myMember"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B"), .Parent = TEXT("/Verse.org/Y"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B/myFunction"), .Parent = TEXT("/Verse.org/Y/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true },
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/Y/B"), .bCanConstruct = false }, // Normal accessibility rules 
				{.Context = TEXT("/Verse.org/Y/B"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = false },
				{.Context = TEXT("/Verse.org/Y/B/myFunction"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = false },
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Scoped, .ConstructorScopeAccessPaths = {TEXT("/Verse.org/Y")}},
				{.Path = TEXT("/Verse.org/X/A/myMember"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B"), .Parent = TEXT("/Verse.org/Y"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/Y/B/myFunction"), .Parent = TEXT("/Verse.org/Y/B"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true },
				{.Context = TEXT("/Verse.org/X"), .Target = TEXT("/Verse.org/Y/B"), .bCanConstruct = false }, // Normal accessibility rules 
				{.Context = TEXT("/Verse.org/Y/B"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true }, // Scoped
				{.Context = TEXT("/Verse.org/Y/B/myFunction"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = true }, // Scoped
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
				{.Path = TEXT("/Verse.org/X"), .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{.Path = TEXT("/Verse.org/X/A"), .Parent = TEXT("/Verse.org/X"), .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Flags = EFlags::Abstract },
				{.Path = TEXT("/Verse.org/X/myFunction"), .Parent = TEXT("/Verse.org/X/A"), .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },

			},
			.Tests =
			{
				{.Context = TEXT("/Verse.org/X/myFunction"), .Target = TEXT("/Verse.org/X/A"), .bCanConstruct = false }, // Abstract
			}
		},
	};

	// Test cases
	{
		for (FAccessibilityTestCase& TestCase : TestCases)
		{
			FRegistryBuilder RegistryBuilder;

			// Populate registry - For tests we will inspect the builder's registry directly 
			// so we do not pollute the global registry instance with test data.
			for (const FAccessibilityTestCase::FTestPathData& TestPathData : TestCase.RegisteredPaths)
			{
				FPathHandle ParentHandle = FPathHandle::Null;
				if(!TestPathData.Parent.IsEmpty())
				{ 
					ParentHandle = RegistryBuilder.FindOrAddPath(TestPathData.Parent);
				}

				FPathHandle Handle = RegistryBuilder.FindOrAddPath(TestPathData.Path);
				FPathData& RegisteredPathData = RegistryBuilder.GetPathDataForWrite(Handle);
				RegisteredPathData.Path = TestPathData.Path;
				RegisteredPathData.Parent = ParentHandle;
				RegisteredPathData.Kind = TestPathData.Kind;
				RegisteredPathData.ReadAccess = TestPathData.ReadAccess;
				RegisteredPathData.WriteAccess = TestPathData.WriteAccess;
				RegisteredPathData.ConstructorAccess = TestPathData.ConstructorAccess;
				RegisteredPathData.Flags = TestPathData.Flags;
				if (!TestPathData.ClassSuper.IsEmpty())
				{
					check(TestPathData.Kind == EPathKind::Class 
						||TestPathData.Kind == EPathKind::Alias
						||TestPathData.Kind == EPathKind::Data);
					FPathHandle UnionHandle = RegistryBuilder.FindOrAddPath(TestPathData.ClassSuper);
					checkf(!UnionHandle.IsNull(), TEXT("Ensure any depended upon path (i.e. '%s') is registered before use in the test case"), *TestPathData.ClassSuper);
					RegisteredPathData.ClassSuper = UnionHandle;
				}
				for (const FString& InterfacePath : TestPathData.Interfaces)
				{
					FPathHandle InterfaceHandle = RegistryBuilder.FindOrAddPath(InterfacePath);
					checkf(!InterfaceHandle.IsNull(), TEXT("Ensure any depended upon path (i.e. '%s') is registered before use in the test case"), *InterfacePath);
					RegisteredPathData.Interfaces.Add(InterfaceHandle);
				}
				for (const FString& ScopeAccessPaths : TestPathData.ReadScopeAccessPaths)
				{
					FPathHandle ScopeAccessHandle = RegistryBuilder.FindOrAddPath(ScopeAccessPaths);
					checkf(!ScopeAccessHandle.IsNull(), TEXT("Ensure any depended upon path (i.e. '%s') is registered before use in the test case"), *ScopeAccessPaths);
					RegisteredPathData.ReadScopeAccessPaths.Add(ScopeAccessHandle);
				}
				for (const FString& ScopeAccessPaths : TestPathData.WriteScopeAccessPaths)
				{
					FPathHandle ScopeAccessHandle = RegistryBuilder.FindOrAddPath(ScopeAccessPaths);
					checkf(!ScopeAccessHandle.IsNull(), TEXT("Ensure any depended upon path (i.e. '%s') is registered before use in the test case"), *ScopeAccessPaths);
					RegisteredPathData.WriteScopeAccessPaths.Add(ScopeAccessHandle);
				}
				for (const FString& ScopeAccessPaths : TestPathData.ConstructorScopeAccessPaths)
				{
					FPathHandle ScopeAccessHandle = RegistryBuilder.FindOrAddPath(ScopeAccessPaths);
					checkf(!ScopeAccessHandle.IsNull(), TEXT("Ensure any depended upon path (i.e. '%s') is registered before use in the test case"), *ScopeAccessPaths);
					RegisteredPathData.ConstructorScopeAccessPaths.Add(ScopeAccessHandle);
				}
			}

			// Run Tests
			for (const FAccessibilityTestCase::FTest& Test : TestCase.Tests)
			{
				if (Test.bCanWrite.IsSet())
				{
					bool bActualResult = RegistryBuilder.Registry.CanWrite(Test.Context, Test.Target);
					TestTrue(FString::Printf(TEXT("%s %s be writable from %s"), *Test.Target, (*Test.bCanWrite ? TEXT("should") : TEXT("should not")), *Test.Context), bActualResult == *Test.bCanWrite);
				}
				if (Test.bCanRead.IsSet())
				{
					bool bActualResult = RegistryBuilder.Registry.CanRead(Test.Context, Test.Target);
					TestTrue(FString::Printf(TEXT("%s %s be readable from %s"), *Test.Target, (*Test.bCanRead ? TEXT("should") : TEXT("should not")), *Test.Context), bActualResult == *Test.bCanRead);
				}
				if (Test.bCanConstruct.IsSet())
				{
					bool bActualResult = RegistryBuilder.Registry.CanConstruct(Test.Context, Test.Target);
					TestTrue(FString::Printf(TEXT("%s %s be constructable from %s"), *Test.Target, (*Test.bCanConstruct ? TEXT("should") : TEXT("should not")), *Test.Context), bActualResult == *Test.bCanConstruct);
				}
			}
		}
	}

	return true;
}
#endif // WITH_TESTS
