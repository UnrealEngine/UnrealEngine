// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/Compare.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogVerbosity.h"
#include "Logging/StructuredLog.h"
#include "Misc/FeedbackContext.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "Misc/VersePath.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "Verse/VersePathRegistry.h"

#include "TestCommon/Expectations.h"
#include "TestHarness.h"

using EAccess = EVerseAccessLevel;

namespace
{

// Captures LogVersePathRegistry warnings while in scope, so a test can check the ones it triggers on purpose without them
// reaching the log, where CI counts every warning as a failure. Warnings and errors are dispatched to the feedback context,
// so overriding it sees them; every other message is passed on to the context it replaced. A warning still captured when
// the scope ends fails the test.
class FExpectedRegistryWarnings final : public FFeedbackContext
{
public:
	FExpectedRegistryWarnings() = default;

	virtual ~FExpectedRegistryWarnings() override
	{
		// Waits for the threads which are logging to this, so that nothing is captured after the check
		Scope.Reset();
		TestCaptured(TEXT("end of the expected warnings scope"), {});
	}

	FExpectedRegistryWarnings(const FExpectedRegistryWarnings&) = delete;
	FExpectedRegistryWarnings& operator=(const FExpectedRegistryWarnings&) = delete;

	// Checks that the warnings captured since the last call are exactly Expected, one case-insensitive substring per warning
	// in any order, then discards them.
	void TestCaptured(const TCHAR* What, TConstArrayView<const TCHAR*> Expected)
	{
		TArray<FString> Unmatched;
		{
			UE::TUniqueLock Lock(Mutex);
			Unmatched = MoveTemp(Captured);
		}

		for (const TCHAR* Substring : Expected)
		{
			const int32 Index = Unmatched.IndexOfByPredicate([Substring](const FString& Warning) { return Warning.Contains(Substring); });
			if (Index == INDEX_NONE)
			{
				FAIL_CHECK(FString::Printf(TEXT("%s: expected a warning containing \"%s\"."), What, Substring));
			}
			else
			{
				Unmatched.RemoveAt(Index);
			}
		}

		for (const FString& Warning : Unmatched)
		{
			FAIL_CHECK(FString::Printf(TEXT("%s: unexpected warning \"%s\"."), What, *Warning));
		}
	}

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (IsCaptured(Verbosity, Category))
		{
			Capture(FString(V));
		}
		else
		{
			Beneath.Serialize(V, Verbosity, Category);
		}
	}

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category, const double Time) override
	{
		if (IsCaptured(Verbosity, Category))
		{
			Capture(FString(V));
		}
		else
		{
			Beneath.Serialize(V, Verbosity, Category, Time);
		}
	}

	virtual void SerializeRecord(const UE::FLogRecord& Record) override
	{
		if (IsCaptured(Record.GetVerbosity(), Record.GetCategoryName()))
		{
			TUtf8StringBuilder<256> Message;
			Record.FormatMessageTo(Message);
			Capture(FString(Message));
		}
		else
		{
			Beneath.SerializeRecord(Record);
		}
	}

private:
	static bool IsCaptured(const ELogVerbosity::Type Verbosity, const FName& Category)
	{
		// Matched by name because LogVersePathRegistry is not exported from CoreUObject.
		static const FName RegistryCategory(TEXT("LogVersePathRegistry"));
		return (Verbosity & ELogVerbosity::VerbosityMask) == ELogVerbosity::Warning && Category == RegistryCategory;
	}

	void Capture(FString&& Warning)
	{
		UE::TUniqueLock Lock(Mutex);
		Captured.Add(MoveTemp(Warning));
	}

	UE::FMutex Mutex;
	TArray<FString> Captured;
	UE::FOutputDeviceBeneathFeedbackContext Beneath{*this};
	TOptional<UE::FFeedbackContextScope> Scope{InPlace, this, UE::EFeedbackContextThreads::All, UE::EFeedbackContextReplace::Output};
};

} // namespace

class FVersePathRegistryTestsBase
{
public:

	void VerifyAppendEvents(const UE::VersePathRegistry::FVersePathRegistry& Registry, const UE::VersePathRegistry::FRegistryEvents& Events,
		const TArrayView<const UE::Core::FWeakVersePath> PathsToAdd, const TArrayView<const UE::Core::FWeakVersePath> PathsToRemove = {}, const TArrayView<const UE::Core::FWeakVersePath> PathsToUpdate = {},
		const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToRemove = {}, const TArrayView<UE::VersePathRegistry::FPathHandle> PathHandlesToUpdate = {});

	// Builder and core registration API.
	void RunBuilderTests();

	// Access control, scoping, and EpicInternal access.
	void RunAccessibilityTests();
	void RunEpicInternalScopeTests();
	void RunEpicInternalCapableRootPayloadTests();
	void RunIgnoreAccessSpecifiersTests();
	void RunIgnoreConstructorAccessSpecifierTests();
	void RunDynamicFieldAccessTests();

	// Ancestor, parent, and derived-data parity.
	void RunDerivedDataParityTests();
	void RunAncestorParityTests();
	void RunClassAncestorParityTests();
	void RunNonPublicAncestorParityTests();
	void RunSharedPathAcrossBuildersTests();

	// Batch append ordering and shared-module reference counting.
	void RunBatchAppendDependencyOrderTests();
	void RunSharedModuleReferenceCountingTests();
	void RunArchiveSerializationTests();

	// Serialized path index stability and load/resave.
	void RunSerializedPathIndexTests();
	void RunSerializedPathStabilityTests();
	void RunSerializedPathLoadResaveTests();
	void RunSerializedPathOverwriteStabilityTests();
	void RunSerializedPathResetClearsCacheTests();

	// Cook strip and editor-optional serialization.
	void RunSerializedPathStripDataTests();
	void RunSerializedPathReferenceCollectorTests();
	void RunStrippedIndexRankTests();
	void RunEditorOptionalDeltaResolutionTests();
	void RunEditorOptionalRegistrationTests();
	void RunIsStrippableTests();
	void RunSerializedPathStripPreservedDataTests();
	void RunEditorOptionalPreservedDataTests();

	// Re-registration events and handle stability.
	void RunRegisterUnregisterTests();
	void RunQueuedUnregistersFlushTogetherTests();
	void RunBatchUnregisterTests();
	void RunPathKindChangeOnReRegistrationTests();
	void RunHandleStabilityTests();
	void RunUpdatedPathsAccuracyTests();
	void RunNoOpReRegisterKeepsIntervalLabelsTests();
	void RunMultiBuilderConflictingDescriptorTests();
	void RunDuplicateScopeListDetectedTests();
	void RunAliasReRegisterNotSpuriousUpdateTests();
	void RunUnresolvedReferenceReRegisterNotSpuriousUpdateTests();
	void RunUnresolvedReferenceResolvedByLaterBuilderInBatchTests();

	// Culling, references, and slot reuse.
	void RunCulledChildTests();
	void RunStaleReferenceAfterCullTests();
	void RunCulledSuperClearedOnReconciledSubclassTests();
	void RunStaleReferenceReportTests();
	void RunFreedSlotDropsScopeGrantsTests();
	void RunScopeGrantFollowsModulePathTests();
	void RunReusedSlotReferenceAliasTests();
	void RunStaleChildIndexAfterModuleCullTests();
	void RunCulledModuleRedefinedAsNonModuleKeptTests();
	void RunCulledSharedModuleUnderNonModuleTests();
	void RunEmptyReRegisterClearsPackageRootsTests();

	// Reparent, move between packages, and registry roots.
	void RunMoveBetweenPackagesKeepsHandlesTests();
	void RunMoveBetweenPackagesKeepsReferencesTests();
	void RunSameBatchReparentDetachesOldEdgeTests();
	void RunSentinelParentReRootedInBatchTests();
	void RunReparentedRootNotDuplicatedInRootsTests();

	// Class super and kind-change edges.
	void RunCrossPackageSuperKindChangeTests();
	void RunFunctionToClassChildReportedTests();
	void RunAliasSuperNotFollowedByInterfaceCheckTests();

	// EpicInternalScope propagation across reparent/cull (security).
	void RunEpicInternalScopeReparentPropagationTests();
	void RunEpicInternalScopeReparentCrossPackageTests();

	// Shared initial registration used by RunHandleStabilityTests / RunUpdatedPathsAccuracyTests / RunCulledChildTests.
	static void RegisterOrgClassData1(UE::VersePathRegistry::FVersePathRegistry& Registry,
		const UE::Core::FStrongVersePath& Org, const UE::Core::FStrongVersePath& C, const UE::Core::FStrongVersePath& D1);

private:
	// Shared fixture for the editor-optional delta tests.
	// Full order: [0]=Module(sv) [1]=Class(sv) [2]=Data_A(stripped) [3]=Fn(sv) [4]=Data_B(stripped)
	static UE::VersePathRegistry::FRegistryBuilder MakeFullFixture();
	// Shared fixture for the EFlags::Preserve strip tests: prefab-style preserved fields interleaved with strippable Data.
	// Full order: [0]=Module(sv) [1]=Class(sv) [2]=Data_A(stripped) [3]=Entity(preserved) [4]=Fn(sv) [5]=Data_B(stripped)
	// [6]=Component(preserved) [7]=ForeignModule(sv)
	static UE::VersePathRegistry::FRegistryBuilder MakePreservedDataFixture();
	// Round-trips a builder through a memory archive using the given strip mode (mirrors the cook -> load path). Needs
	// friend access to FRegistryBuilder's private default constructor, so it lives here rather than as a free function.
	static UE::VersePathRegistry::FRegistryBuilder RoundTripBuilder(UE::VersePathRegistry::FRegistryBuilder& In, UE::VersePathRegistry::ESerializeStripMode StripMode);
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
	
	// UpdatedPaths holds valid handles whose data should be re-read, so PathHandlesToUpdate is unused.
	if (TestEqual(TEXT("Expected updated path events"), Events.UpdatedPaths.Num(), PathsToUpdate.Num()))
	{
		for (const FPathHandle UpdatedHandle : Events.UpdatedPaths)
		{
			FPathData UpdatedPath;
			TestTrue(TEXT("Updated handles should be valid"), Registry.IsValidHandle(UpdatedHandle));
			TestTrue(TEXT("Expect to be able to find updated path data by event path handle"), Registry.TryGetPathData(UpdatedHandle, UpdatedPath));
			TestTrue(TEXT("Expect updated path data to match something that was updated via builder"), PathsToUpdate.Contains(UpdatedPath.Path));
		}
	}
};

void FVersePathRegistryTestsBase::RegisterOrgClassData1(UE::VersePathRegistry::FVersePathRegistry& Registry,
	const UE::Core::FStrongVersePath& Org, const UE::Core::FStrongVersePath& C, const UE::Core::FStrongVersePath& D1)
{
	using namespace UE::VersePathRegistry;
	FRegistryBuilder Builder(TEXT("P"));
	Builder.RegisterPath({ .Path { Org }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { C }, .Parent { Org }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path { D1 }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Registry.RegisterPackagePaths(Builder);
}

// =====================================================================================================
// Builder and core registration API
// =====================================================================================================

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

// =====================================================================================================
// Access control, scoping, and EpicInternal access
// =====================================================================================================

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
		// Module targets. Like any definition, a module is checked against its enclosing module, which is its parent.
		{
			.RegisteredPaths =
			{
				/*
					X<internal> := module:
						Inner<internal> := module:
							Deeper<internal> := module:
							C<internal> := class:
						A := class:
							myFunction():void=
								Inner.C{}
					Y<internal> := module:
						B := class:
							myFunction():void=
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/Inner" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/Inner/Deeper" }, .Parent { "/verse.org/X/Inner" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/Inner/C" }, .Parent { "/verse.org/X/Inner" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/A/myFunction" }, .Parent { "/verse.org/X/A" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B/myFunction" }, .Parent { "/verse.org/Y/B" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X" }, .Target { "/verse.org/X/Inner" }, .bCanRead = true },
				{ .Context { "/verse.org/X/A/myFunction" }, .Target { "/verse.org/X/Inner" }, .bCanRead = true },
				{ .Context { "/verse.org/X/Inner/C" }, .Target { "/verse.org/X/Inner" }, .bCanRead = true },
				{ .Context { "/verse.org/Y/B/myFunction" }, .Target { "/verse.org/X/Inner" }, .bCanRead = false },
				{ .Context { "/verse.org/X/Inner/C" }, .Target { "/verse.org/X/Inner/Deeper" }, .bCanRead = true },
				{ .Context { "/verse.org/X/A" }, .Target { "/verse.org/X/Inner/Deeper" }, .bCanRead = false }, // Enclosed by Inner, not X
				{ .Context { "/verse.org/Y/B" }, .Target { "/verse.org/X" }, .bCanRead = true }, // Enclosed by /verse.org
			}
		},
		{
			.RegisteredPaths =
			{
				/*
					X<internal> := module:
						Inner<scoped{/verse.org/Y}> := module:
						A := class:
					Y<internal> := module:
						B := class:
					Z<internal> := module:
						D := class:
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X/Inner" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { UE::Core::FStrongVersePath("/verse.org/Y") } },
				{ .Path { "/verse.org/X/A" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Z" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Z/D" }, .Parent { "/verse.org/Z" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/X/A" }, .Target { "/verse.org/X/Inner" }, .bCanRead = true }, // Enclosed by X
				{ .Context { "/verse.org/Y/B" }, .Target { "/verse.org/X/Inner" }, .bCanRead = true }, // Scoped
				{ .Context { "/verse.org/Z/D" }, .Target { "/verse.org/X/Inner" }, .bCanRead = false },
			}
		},
		{
			.RegisteredPaths =
			{
				// A root module has no enclosing module, so it stands in for its own. The compiler makes the modules of a Verse
				// path public, so this only comes from registered paths that it did not produce.
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public  },
				{ .Path { "/verse.org/Y" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/Y/B" }, .Parent { "/verse.org/Y" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/root.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { UE::Core::FStrongVersePath("/verse.org/Y") } },
				{ .Path { "/root.org/C" }, .Parent { "/root.org" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/root.org/C" }, .Target { "/root.org" }, .bCanRead = true },
				{ .Context { "/verse.org/Y/B" }, .Target { "/root.org" }, .bCanRead = true }, // Scoped
				{ .Context { "/verse.org" }, .Target { "/root.org" }, .bCanRead = false },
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
		{
			.RegisteredPaths =
			{
				/*
					Like CScope::CanAccess, a definition is only accessible where every definition enclosing it is readable.

					M<public> := module:
						c<internal> := class:
							F<public>:int = 0
							var V<public>:int = 0
							H<public>():int = 0
							P<private>:int = 0
							SF<scoped{X}>:int = 0
						s<scoped{X}> := class:
							F<public>:int = 0
						I<internal> := module:
							d<public> := class<public>:
								G<public>:int = 0
						mFn():void = {}
					N<public> := module:
						nFn():void = {}
					X<public> := module:
						xFn():void = {}
				*/
				{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/M" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/M/c" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/M/c/F" }, .Parent { "/verse.org/M/c" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/M/c/V" }, .Parent { "/verse.org/M/c" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Public, .Flags = EFlags::Var },
				{ .Path { "/verse.org/M/c/H" }, .Parent { "/verse.org/M/c" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/M/c/P" }, .Parent { "/verse.org/M/c" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private },
				{ .Path { "/verse.org/M/c/SF" }, .Parent { "/verse.org/M/c" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { UE::Core::FStrongVersePath("/verse.org/X") } },
				{ .Path { "/verse.org/M/s" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { UE::Core::FStrongVersePath("/verse.org/X") } },
				{ .Path { "/verse.org/M/s/F" }, .Parent { "/verse.org/M/s" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/M/I" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/M/I/d" }, .Parent { "/verse.org/M/I" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Public },
				{ .Path { "/verse.org/M/I/d/G" }, .Parent { "/verse.org/M/I/d" }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/M/mFn" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/N" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/N/nFn" }, .Parent { "/verse.org/N" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
				{ .Path { "/verse.org/X" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
				{ .Path { "/verse.org/X/xFn" }, .Parent { "/verse.org/X" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
			},
			.Tests =
			{
				{ .Context { "/verse.org/M/mFn" }, .Target { "/verse.org/M/c/F" }, .bCanRead = true },
				{ .Context { "/verse.org/N/nFn" }, .Target { "/verse.org/M/c/F" }, .bCanRead = false }, // c is internal to M
				{ .Context { "/verse.org/N/nFn" }, .Target { "/verse.org/M/c/H" }, .bCanRead = false },
				{ .Context { "/verse.org/M/mFn" }, .Target { "/verse.org/M/c/V" }, .bCanRead = true, .bCanWrite = true },
				{ .Context { "/verse.org/N/nFn" }, .Target { "/verse.org/M/c/V" }, .bCanRead = false, .bCanWrite = false },
				{ .Context { "/verse.org/M/c/H" }, .Target { "/verse.org/M/c/P" }, .bCanRead = true }, // Private to its class, and the class is readable there
				{ .Context { "/verse.org/X/xFn" }, .Target { "/verse.org/M/c/SF" }, .bCanRead = false }, // Scoped to X, but c isn't readable from X
				{ .Context { "/verse.org/X/xFn" }, .Target { "/verse.org/M/s/F" }, .bCanRead = true }, // s is scoped to X
				{ .Context { "/verse.org/M/mFn" }, .Target { "/verse.org/M/s/F" }, .bCanRead = true }, // s is declared in M
				{ .Context { "/verse.org/N/nFn" }, .Target { "/verse.org/M/s/F" }, .bCanRead = false },
				{ .Context { "/verse.org/M/mFn" }, .Target { "/verse.org/M/I/d/G" }, .bCanRead = true }, // I is internal to M
				{ .Context { "/verse.org/N/nFn" }, .Target { "/verse.org/M/I/d/G" }, .bCanRead = false },
				{ .Context { "/verse.org/M/mFn" }, .Target { "/verse.org/M/I/d" }, .bCanConstruct = true },
				{ .Context { "/verse.org/N/nFn" }, .Target { "/verse.org/M/I/d" }, .bCanConstruct = false }, // The constructor is public, but I isn't readable from N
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

// CanAccessDynamicField answers whether a caller could reference a field with the given access level. The declaring class grants what it
// does for a static field, and each scope grants as well: a module a scoped field names, or where a field without a declaring class is
// declared. Each expectation matches what the compiler reports.
void FVersePathRegistryTestsBase::RunDynamicFieldAccessTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	/*
		M<public> := module:
			X<internal> := module:
				Child<internal> := module:
					childFn():void = {}
				xFn():void = {}
				xc<public> := class:
			c<public> := class:
				cFn():void = {}
			d<public> := class(c):
				dFn():void = {}
			e<public> := class:
				eFn():void = {}
			ic<internal> := class:
				icFn():void = {}
			sc<scoped{N}> := class:
			mFn():void = {}
		N<public> := module:
			nd<public> := class(M.c):
				ndFn():void = {}
			nFn():void = {}
		O<public> := module:
			oFn():void = {}
		S<scoped{N}> := module:
			sic<internal> := class:
			spc<public> := class:
	*/
	const FRegistryBuilder::FPathDesc PathDescs[] =
	{
		{ .Path { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/M" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/M/X" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/X/Child" }, .Parent { "/verse.org/M/X" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/X/Child/childFn" }, .Parent { "/verse.org/M/X/Child" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/X/xFn" }, .Parent { "/verse.org/M/X" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/c" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/M/c/cFn" }, .Parent { "/verse.org/M/c" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/d" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ClassSuper { "/verse.org/M/c" } },
		{ .Path { "/verse.org/M/d/dFn" }, .Parent { "/verse.org/M/d" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/e" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/M/e/eFn" }, .Parent { "/verse.org/M/e" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/ic" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/ic/icFn" }, .Parent { "/verse.org/M/ic" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/M/sc" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { FStrongVersePath("/verse.org/N") } },
		{ .Path { "/verse.org/M/X/xc" }, .Parent { "/verse.org/M/X" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/M/mFn" }, .Parent { "/verse.org/M" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/N" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/N/nd" }, .Parent { "/verse.org/N" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ClassSuper { "/verse.org/M/c" } },
		{ .Path { "/verse.org/N/nd/ndFn" }, .Parent { "/verse.org/N/nd" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/N/nFn" }, .Parent { "/verse.org/N" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/O" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public },
		{ .Path { "/verse.org/O/oFn" }, .Parent { "/verse.org/O" }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/S" }, .Parent { "/verse.org" }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { FStrongVersePath("/verse.org/N") } },
		{ .Path { "/verse.org/S/sic" }, .Parent { "/verse.org/S" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal },
		{ .Path { "/verse.org/S/spc" }, .Parent { "/verse.org/S" }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public },
	};

	FVersePathRegistry Registry;
	Registry.DeclareEpicInternalCapableRoot(FStrongVersePath("/verse.org/N"));
	FRegistryBuilder Builder(TEXT("ScopeAccessTestPackage"));
	for (const FRegistryBuilder::FPathDesc& PathDesc : PathDescs)
	{
		const bool bResult = Builder.RegisterPath(PathDesc);
		check(bResult);
	}
	Registry.RegisterPackagePaths(Builder);

	struct FTest
	{
		FStrongVersePath Context;
		FStrongVersePath DeclaringClass;
		EAccess AccessLevel;
		TArray<FStrongVersePath> Scopes;
		bool bExpected;
	};

	const FTest Tests[] =
	{
		// Internal: the scope is where the field is declared, so its module and everything under it are granted
		{ .Context { "/verse.org/M/X/xFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/X") }, .bExpected = true },
		{ .Context { "/verse.org/M/X/Child/childFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/X") }, .bExpected = true },
		{ .Context { "/verse.org/M/X" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/X") }, .bExpected = true },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/X") }, .bExpected = false }, // The scope's parent
		{ .Context { "/verse.org/M/c/cFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/X") }, .bExpected = false }, // Beside the scope
		{ .Context { "/verse.org/N/nFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/X") }, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = true }, // Declared in class c, so module M
		{ .Context { "/verse.org/N/nFn" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Internal, .Scopes = {}, .bExpected = false },

		// Scoped: any listed module grants its own subtree, whatever access level the module itself has
		{ .Context { "/verse.org/N/nFn" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/M/X"), FStrongVersePath("/verse.org/N") }, .bExpected = true },
		{ .Context { "/verse.org/M/X/Child/childFn" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/M/X"), FStrongVersePath("/verse.org/N") }, .bExpected = true },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/M/X"), FStrongVersePath("/verse.org/N") }, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/N") }, .bExpected = false }, // N is public
		{ .Context { "/verse.org/M/X/xFn" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/Unregistered"), FStrongVersePath("/verse.org/M/X") }, .bExpected = true },
		{ .Context { "/verse.org/M/X/xFn" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/Unregistered") }, .bExpected = false },

		// Private: only the scope class itself, not its subclasses or its module
		{ .Context { "/verse.org/M/c/cFn" }, .AccessLevel = EAccess::Private, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = true },
		{ .Context { "/verse.org/M/d/dFn" }, .AccessLevel = EAccess::Private, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = false },
		{ .Context { "/verse.org/M/e/eFn" }, .AccessLevel = EAccess::Private, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Private, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Private, .Scopes = { FStrongVersePath("/verse.org/M") }, .bExpected = false }, // A module isn't a class

		// Protected: the scope class and its subclasses, in any module
		{ .Context { "/verse.org/M/c/cFn" }, .AccessLevel = EAccess::Protected, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = true },
		{ .Context { "/verse.org/M/d/dFn" }, .AccessLevel = EAccess::Protected, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = true },
		{ .Context { "/verse.org/N/nd/ndFn" }, .AccessLevel = EAccess::Protected, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = true },
		{ .Context { "/verse.org/M/e/eFn" }, .AccessLevel = EAccess::Protected, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Protected, .Scopes = { FStrongVersePath("/verse.org/M/c") }, .bExpected = false },

		// Public needs no scope, and EpicInternal follows the context's EpicInternalScope flag
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/N/nFn" }, .AccessLevel = EAccess::EpicInternal, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/M/mFn" }, .AccessLevel = EAccess::EpicInternal, .Scopes = {}, .bExpected = false },

		// Every level also needs the declaring class to be readable from the context, enclosing modules included
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/M/mFn" }, .DeclaringClass { "/verse.org/M/ic" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/ic" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = false }, // ic is internal to M
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/S/spc" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = true }, // S is scoped to N
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/S/sic" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = false }, // From FN 42.00, S's scoped grant doesn't reach its internal class
		{ .Context { "/verse.org/M/mFn" }, .DeclaringClass { "/verse.org/M/X/xc" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = true }, // X is internal to M
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/X/xc" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = false },
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/sc" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = true }, // sc is scoped to N
		{ .Context { "/verse.org/O/oFn" }, .DeclaringClass { "/verse.org/M/sc" }, .AccessLevel = EAccess::Public, .Scopes = {}, .bExpected = false },
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/ic" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/N"), FStrongVersePath("/verse.org/M") }, .bExpected = false }, // N is a scope, but ic isn't readable there
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/N"), FStrongVersePath("/verse.org/M") }, .bExpected = true },
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/ic" }, .AccessLevel = EAccess::EpicInternal, .Scopes = {}, .bExpected = false },
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::EpicInternal, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/M/mFn" }, .DeclaringClass { "/verse.org/M/ic" }, .AccessLevel = EAccess::Internal, .Scopes = { FStrongVersePath("/verse.org/M") }, .bExpected = true },
		{ .Context { "/verse.org/M/ic/icFn" }, .DeclaringClass { "/verse.org/M/ic" }, .AccessLevel = EAccess::Private, .Scopes = { FStrongVersePath("/verse.org/M/ic") }, .bExpected = true },

		// The declaring class grants what it does for a static field, so a field declared in it needs no scope for that
		{ .Context { "/verse.org/M/mFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Internal, .Scopes = {}, .bExpected = true }, // c's module
		{ .Context { "/verse.org/M/X/xFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Internal, .Scopes = {}, .bExpected = true }, // Under c's module
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Internal, .Scopes = {}, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/N") }, .bExpected = true }, // c's module, next to N
		{ .Context { "/verse.org/N/nFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/N") }, .bExpected = true },
		{ .Context { "/verse.org/O/oFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Scoped, .Scopes = { FStrongVersePath("/verse.org/N") }, .bExpected = false },
		{ .Context { "/verse.org/M/c/cFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Private, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/M/d/dFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Private, .Scopes = {}, .bExpected = false },
		{ .Context { "/verse.org/M/mFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Private, .Scopes = {}, .bExpected = false },
		{ .Context { "/verse.org/M/d/dFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Protected, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/N/nd/ndFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Protected, .Scopes = {}, .bExpected = true },
		{ .Context { "/verse.org/M/e/eFn" }, .DeclaringClass { "/verse.org/M/c" }, .AccessLevel = EAccess::Protected, .Scopes = {}, .bExpected = false },
	};

	for (const FTest& Test : Tests)
	{
		TUtf8StringBuilder<256> ScopeList;
		for (const FStrongVersePath& Scope : Test.Scopes)
		{
			if (ScopeList.Len() > 0)
			{
				ScopeList << UTF8TEXT(", ");
			}
			Scope.ToString(ScopeList);
		}
		const bool bActualResult = Registry.CanAccessDynamicField(Test.Context, Test.DeclaringClass, Test.AccessLevel, Test.Scopes);
		TestTrue(FString::Printf(TEXT("Access level %d declared in [%hs] with scopes [%hs] %hs grant %hs"), static_cast<int32>(Test.AccessLevel), *Test.DeclaringClass.ToString(), *ScopeList,
			(Test.bExpected ? "should" : "should not"), *Test.Context.ToString()), bActualResult == Test.bExpected);
	}

	// Every class registers with its package, so a declaring class the registry doesn't know is stale data and fails closed, even for a public field
	{
		FExpectedRegistryWarnings ExpectedWarnings;
		TestFalse(TEXT("A public field of an unregistered declaring class is denied"), Registry.CanAccessDynamicField(FStrongVersePath("/verse.org/N/nFn"), FStrongVersePath("/verse.org/M/Unregistered"), EAccess::Public, {}));
		ExpectedWarnings.TestCaptured(TEXT("Unregistered declaring class"), { TEXT("Declaring class path /verse.org/M/Unregistered does not exist") });
	}

	// Static queries follow FN 42.00 as well, so the scoped module's grant doesn't reach its internal class there either
	TestFalse(TEXT("CanRead denies an internal class through a scoped enclosing module"), Registry.CanRead(FStrongVersePath("/verse.org/N/nFn"), FStrongVersePath("/verse.org/S/sic")));

	// A caller the registry doesn't know is denied, and reported like an unknown CanRead context
	{
		FExpectedRegistryWarnings ExpectedWarnings;
		const FStrongVersePath Scopes[] = { FStrongVersePath("/verse.org/M/X") };
		TestFalse(TEXT("An unregistered caller is denied"), Registry.CanAccessDynamicField(FStrongVersePath("/verse.org/Unregistered/fn"), FStrongVersePath("/verse.org/M/c"), EAccess::Internal, Scopes));
		ExpectedWarnings.TestCaptured(TEXT("Unregistered caller"), { TEXT("does not exist") });
	}

	// An unknown caller is denied a public field too, so a caller whose path was lost can't read more than it could otherwise
	{
		FExpectedRegistryWarnings ExpectedWarnings;
		TestFalse(TEXT("An unregistered caller is denied a public field"), Registry.CanAccessDynamicField(FStrongVersePath("/verse.org/Unregistered/fn"), FStrongVersePath("/verse.org/M/ic"), EAccess::Public, {}));
		ExpectedWarnings.TestCaptured(TEXT("Unregistered caller of a public field"), { TEXT("does not exist") });
	}

	// The invalid handle is an unknown caller as well, even for a public field with no declaring class
	{
		FExpectedRegistryWarnings ExpectedWarnings;
		TestFalse(TEXT("A caller without a Verse path is denied a public field"), Registry.CanAccessDynamicField(InvalidVersePathHandle, InvalidVersePathHandle, EAccess::Public, {}));
		ExpectedWarnings.TestCaptured(TEXT("Caller without a Verse path"), { TEXT("does not exist") });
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
	const FStrongVersePath NestedClassMemberPath("/example.com/Proj/Sub/ProjClass/Member");
	const FStrongVersePath NestedClassMethodPath("/example.com/Proj/Sub/ProjClass/Method");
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
			Builder.RegisterPath({ .Path = NestedClassMemberPath, .Parent = NestedClassPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = NestedClassMethodPath, .Parent = NestedClassPath, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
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
		TestTrue(TEXT("Public member of an EpicInternal class readable from inside the class"), Registry.CanRead(NestedClassMethodPath, NestedClassMemberPath));
		TestFalse(TEXT("Public member of an EpicInternal class not readable from outside the root"), Registry.CanRead(DomainPath, NestedClassMemberPath));
	}

	// No declaration: nothing flagged, EpicInternal denied
	{
		FVersePathRegistry Registry;
		FRegistryBuilder Content = MakeContentBuilder();
		Registry.RegisterPackagePaths(Content);

		TestFalse(TEXT("Root not flagged without a declaration"), HasFlag(Registry, RootPath));
		TestFalse(TEXT("Nested class not flagged without a declaration"), HasFlag(Registry, NestedClassPath));
		TestFalse(TEXT("EpicInternal denied without a declaration"), Registry.CanRead(NestedModulePath, NestedClassPath));
		// Enclosing the context grants public, internal and scoped definitions, but an EpicInternal class still needs an Epic context
		TestFalse(TEXT("Public member of an EpicInternal class denied from inside the class without a declaration"), Registry.CanRead(NestedClassMethodPath, NestedClassMemberPath));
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

// A cooked client never compiles Verse, so it only learns the capable roots from the payloads it loads. Every registry here
// has nothing declared directly, like a cooked client.
void FVersePathRegistryTestsBase::RunEpicInternalCapableRootPayloadTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath DomainPath("/example.com");
	const FStrongVersePath RootPath("/example.com/Proj");
	const FStrongVersePath ProjClassPath("/example.com/Proj/ProjClass");
	const FStrongVersePath ProjMethodPath("/example.com/Proj/ProjClass/Method");
	const FStrongVersePath AssetsModulePath("/example.com/Proj/AssetsSub");
	const FStrongVersePath AssetsFunctionPath("/example.com/Proj/AssetsSub/AssetFunction");
	const FStrongVersePath OtherModulePath("/example.com/Other");
	const FStrongVersePath OtherFunctionPath("/example.com/Other/OtherFunction");
	const FStrongVersePath BuiltinDomainPath("/Verse.org");
	const FStrongVersePath BuiltinModulePath("/Verse.org/Verse");
	const FStrongVersePath EpicDomainPath("/Fortnite.com");
	const FStrongVersePath EpicModulePath("/Fortnite.com/Devices");
	const FStrongVersePath EpicClassPath("/Fortnite.com/Devices/epic_device");
	const FStrongVersePath EpicFunctionPath("/Fortnite.com/Devices/UseDevice");

	// An InternalUser package as a compiler that predates the payload roots built it
	auto MakeRootlessContentBuilder = [&DomainPath, &RootPath, &ProjClassPath, &ProjMethodPath]()
		{
			FRegistryBuilder Builder(TEXT("Proj"));
			Builder.RegisterPath({ .Path = DomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = RootPath, .Parent = DomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = ProjClassPath, .Parent = RootPath, .Kind = EPathKind::Class, .ReadAccess = EAccess::EpicInternal });
			Builder.RegisterPath({ .Path = ProjMethodPath, .Parent = ProjClassPath, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
			return Builder;
		};

	// An InternalUser package, whose Verse path is a capable root
	auto MakeContentBuilder = [&MakeRootlessContentBuilder, &RootPath]()
		{
			FRegistryBuilder Builder = MakeRootlessContentBuilder();
			Builder.DeclareEpicInternalCapableRoot(RootPath);
			return Builder;
		};

	// The project's assets package shares the root but isn't capable itself
	auto MakeAssetsBuilder = [&]()
		{
			FRegistryBuilder Builder(TEXT("Proj/Assets"));
			Builder.RegisterPath({ .Path = DomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = RootPath, .Parent = DomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = AssetsModulePath, .Parent = RootPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = AssetsFunctionPath, .Parent = AssetsModulePath, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
			return Builder;
		};

	// A PublicUser package in the same domain
	auto MakeOtherBuilder = [&]()
		{
			FRegistryBuilder Builder(TEXT("Other"));
			Builder.RegisterPath({ .Path = DomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = OtherModulePath, .Parent = DomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path = OtherFunctionPath, .Parent = OtherModulePath, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
			return Builder;
		};

	auto HasFlag = [](const FVersePathRegistry& Registry, const FWeakVersePath Path)
		{
			FPathData PathData;
			return Registry.TryGetPathData(Path, PathData) && PathData.IsEpicInternalScope();
		};

	for (const ESerializeStripMode StripMode : { ESerializeStripMode::None, ESerializeStripMode::StripData })
	{
		const TCHAR* Mode = (StripMode == ESerializeStripMode::StripData) ? TEXT("cooked") : TEXT("saved");

		// The package's own payload declares its root
		{
			FVersePathRegistry Registry;
			FRegistryBuilder SavedContent = MakeContentBuilder();
			FRegistryBuilder Content = RoundTripBuilder(SavedContent, StripMode);
			Registry.RegisterPackagePaths(Content);
			FRegistryBuilder SavedOther = MakeOtherBuilder();
			FRegistryBuilder Other = RoundTripBuilder(SavedOther, StripMode);
			Registry.RegisterPackagePaths(Other);

			TestTrue(FString::Printf(TEXT("A %s payload's root is flagged"), Mode), HasFlag(Registry, RootPath));
			TestTrue(FString::Printf(TEXT("A %s payload's rows under its root are flagged"), Mode), HasFlag(Registry, ProjMethodPath));
			TestFalse(FString::Printf(TEXT("The domain above a %s payload's root isn't flagged"), Mode), HasFlag(Registry, DomainPath));
			TestTrue(FString::Printf(TEXT("EpicInternal class readable from under a %s payload's root"), Mode), Registry.CanRead(ProjMethodPath, ProjClassPath));
			TestFalse(FString::Printf(TEXT("EpicInternal class not readable from another package next to a %s payload's root"), Mode), Registry.CanRead(OtherFunctionPath, ProjClassPath));
		}

		// The builtins payload carries the Epic domains, which grant packages that declare no root of their own
		{
			FVersePathRegistry Registry;
			FRegistryBuilder SavedBuiltins(UVersePathRegistryPayload::BuiltinsPackageName);
			SavedBuiltins.RegisterPath({ .Path = BuiltinDomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			SavedBuiltins.RegisterPath({ .Path = BuiltinModulePath, .Parent = BuiltinDomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			SavedBuiltins.DeclareEpicInternalCapableRoot(BuiltinDomainPath);
			SavedBuiltins.DeclareEpicInternalCapableRoot(EpicDomainPath);
			FRegistryBuilder Builtins = RoundTripBuilder(SavedBuiltins, StripMode);
			Registry.RegisterPackagePaths(Builtins);

			FRegistryBuilder SavedEpic(TEXT("FortniteDevices"));
			SavedEpic.RegisterPath({ .Path = EpicDomainPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			SavedEpic.RegisterPath({ .Path = EpicModulePath, .Parent = EpicDomainPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			SavedEpic.RegisterPath({ .Path = EpicClassPath, .Parent = EpicModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::EpicInternal });
			SavedEpic.RegisterPath({ .Path = EpicFunctionPath, .Parent = EpicModulePath, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
			FRegistryBuilder Epic = RoundTripBuilder(SavedEpic, StripMode);
			Registry.RegisterPackagePaths(Epic);
			FRegistryBuilder SavedOther = MakeOtherBuilder();
			FRegistryBuilder Other = RoundTripBuilder(SavedOther, StripMode);
			Registry.RegisterPackagePaths(Other);

			TestTrue(FString::Printf(TEXT("A builtin row under a domain from a %s builtins payload is flagged"), Mode), HasFlag(Registry, BuiltinModulePath));
			TestTrue(FString::Printf(TEXT("A later package's row under a domain from a %s builtins payload is flagged"), Mode), HasFlag(Registry, EpicFunctionPath));
			TestTrue(FString::Printf(TEXT("EpicInternal class readable under a domain from a %s builtins payload"), Mode), Registry.CanRead(EpicFunctionPath, EpicClassPath));
			TestFalse(FString::Printf(TEXT("EpicInternal class under an Epic domain not readable from a %s creator payload"), Mode), Registry.CanRead(OtherFunctionPath, EpicClassPath));
		}

		// A package that registered under the root before the payload that declares it is flagged once that payload registers.
		// The shared root module is unchanged by the second registration, so only the new root can flip the first package's rows.
		{
			FVersePathRegistry Registry;

			// Enough live paths that registering the payload takes the incremental bake, which only re-bakes the unchanged rows
			// under the root because the root is new. A full bake would flag them either way.
			const FStrongVersePath FillerPath("/filler");
			{
				FRegistryBuilder Filler(TEXT("Filler"));
				Filler.RegisterPath({ .Path = FillerPath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				for (int32 Index = 0; Index < 12; ++Index)
				{
					const FStrongVersePath FillerModulePath(*FString::Printf(TEXT("/filler/m%d"), Index));
					Filler.RegisterPath({ .Path = FillerModulePath, .Parent = FillerPath, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
				}
				Registry.RegisterPackagePaths(Filler);
			}

			FRegistryBuilder SavedAssets = MakeAssetsBuilder();
			FRegistryBuilder Assets = RoundTripBuilder(SavedAssets, StripMode);
			Registry.RegisterPackagePaths(Assets);
			TestFalse(FString::Printf(TEXT("Assets row isn't flagged before the %s payload declaring its root registers"), Mode), HasFlag(Registry, AssetsFunctionPath));

			// An access query builds the interval labels, and only an incremental bake leaves them dirty
			(void)Registry.CanRead(AssetsFunctionPath, AssetsModulePath);
			TestTrue(FString::Printf(TEXT("Interval labels valid before the %s payload declaring the root registers"), Mode), Registry.bIntervalLabelsValid);

			FRegistryBuilder SavedContent = MakeContentBuilder();
			FRegistryBuilder Content = RoundTripBuilder(SavedContent, StripMode);
			FRegistryEvents Events;
			Registry.RegisterPackagePaths(Content, &Events);

#if !WITH_EDITOR
			// The editor rebuilds the labels before its update broadcast, whichever bake ran
			TestFalse(FString::Printf(TEXT("A %s payload declaring the root takes the incremental bake"), Mode), Registry.bIntervalLabelsValid);
#endif
			TestTrue(FString::Printf(TEXT("Shared root is flagged once a %s payload declares it"), Mode), HasFlag(Registry, RootPath));
			TestTrue(FString::Printf(TEXT("Earlier package's module is flagged once a %s payload declares the root"), Mode), HasFlag(Registry, AssetsModulePath));
			TestTrue(FString::Printf(TEXT("Earlier package's function is flagged once a %s payload declares the root"), Mode), HasFlag(Registry, AssetsFunctionPath));
			TestTrue(FString::Printf(TEXT("EpicInternal class readable from the earlier package after a %s payload declares the root"), Mode), Registry.CanRead(AssetsFunctionPath, ProjClassPath));
			TestTrue(FString::Printf(TEXT("Flipped root is reported as updated after a %s payload declares it"), Mode), Events.UpdatedPaths.Contains(Registry.FindPath(RootPath)));
			TestTrue(FString::Printf(TEXT("Earlier package's flipped module is reported as updated after a %s payload declares the root"), Mode), Events.UpdatedPaths.Contains(Registry.FindPath(AssetsModulePath)));
			TestTrue(FString::Printf(TEXT("Earlier package's flipped function is reported as updated after a %s payload declares the root"), Mode), Events.UpdatedPaths.Contains(Registry.FindPath(AssetsFunctionPath)));
		}

		// A payload saved before builders kept their roots ends after its path descriptors. The roots array is the last field,
		// so that format is a rootless payload without its empty roots array.
		{
			FRegistryBuilder SavedContent = MakeRootlessContentBuilder();
			TArray<uint8> Buffer;
			FCustomVersionContainer WrittenVersions;
			{
				FMemoryWriter Writer(Buffer);
				SavedContent.Serialize(Writer, StripMode);
				WrittenVersions = Writer.GetCustomVersions();
			}
			int32 TrailingRootCount = INDEX_NONE;
			if (Buffer.Num() >= int32(sizeof(TrailingRootCount)))
			{
				FMemory::Memcpy(&TrailingRootCount, Buffer.GetData() + Buffer.Num() - sizeof(TrailingRootCount), sizeof(TrailingRootCount));
			}
			if (TestEqual(FString::Printf(TEXT("A rootless %s payload ends with an empty roots array"), Mode), TrailingRootCount, 0))
			{
				Buffer.SetNum(Buffer.Num() - sizeof(TrailingRootCount));

				FRegistryBuilder Content;
				FMemoryReader Reader(Buffer);
				Reader.SetCustomVersions(WrittenVersions);
				Reader.SetCustomVersion(FVersePathRegistrySerializationVersion::GUID, FVersePathRegistrySerializationVersion::AddPreserve, TEXT("VersePathRegistry"));
				Reader << Content;
				TestFalse(FString::Printf(TEXT("A %s payload from before roots were kept doesn't read past its end"), Mode), Reader.IsError());
				TestEqual(*FString::Printf(TEXT("A %s payload from before roots were kept is read to its end"), Mode), Reader.Tell(), int64(Buffer.Num()));

				FVersePathRegistry Registry;
				Registry.RegisterPackagePaths(Content);
				TestTrue(FString::Printf(TEXT("A %s payload from before roots were kept still registers its paths"), Mode), Registry.FindPath(ProjMethodPath) != FPathHandle::Null);
				TestFalse(FString::Printf(TEXT("A %s payload from before roots were kept declares no root"), Mode), HasFlag(Registry, RootPath));
			}
		}
	}
}

void FVersePathRegistryTestsBase::RunIgnoreAccessSpecifiersTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath OwnerModulePath("/example.com/Owner");
	const FStrongVersePath OwnerClassPath("/example.com/Owner/OwnerClass");
	const FStrongVersePath EditableFieldPath("/example.com/Owner/OwnerClass/EditableField");
	const FStrongVersePath EngineWrittenFieldPath("/example.com/Owner/OwnerClass/EngineWrittenField");
	const FStrongVersePath PrivateFieldPath("/example.com/Owner/OwnerClass/PrivateField");
	const FStrongVersePath ForeignModulePath("/example.com/Foreign");

	// One flag serves both declarations: @editable{EditorIgnoreAccessSpecifiers := true} on a private editable, and
	// @validator_ignore_access_specifiers on an epic_internal field without @editable
	FRegistryBuilder Builder(TEXT("Owner"));
	Builder.RegisterPath({ .Path = OwnerModulePath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path = OwnerClassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path = EditableFieldPath, .Parent = OwnerClassPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private, .Flags = EFlags::IgnoreAccessSpecifiers });
	Builder.RegisterPath({ .Path = EngineWrittenFieldPath, .Parent = OwnerClassPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::EpicInternal, .Flags = EFlags::IgnoreAccessSpecifiers });
	Builder.RegisterPath({ .Path = PrivateFieldPath, .Parent = OwnerClassPath, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private });
	Builder.RegisterPath({ .Path = ForeignModulePath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	auto HasIgnoreAccessSpecifiersFlag = [](const FVersePathRegistry& Registry, const FWeakVersePath Path)
		{
			FPathData PathData;
			return Registry.TryGetPathData(Path, PathData) && PathData.IsIgnoreAccessSpecifiers();
		};

	{
		FVersePathRegistry Registry;
		// An epic_internal field is only readable from a row inside an EpicInternal-capable root, which must be declared
		// before the paths are appended so the owner class picks up EpicInternalScope at registration
		Registry.DeclareEpicInternalCapableRoot(OwnerModulePath);
		Registry.RegisterPackagePaths(Builder);

		TestTrue(TEXT("IgnoreAccessSpecifiers flag survives registration on the editable field"), HasIgnoreAccessSpecifiersFlag(Registry, EditableFieldPath));
		TestTrue(TEXT("IgnoreAccessSpecifiers flag survives registration on the engine-written field"), HasIgnoreAccessSpecifiersFlag(Registry, EngineWrittenFieldPath));
		TestFalse(TEXT("Untagged sibling has no IgnoreAccessSpecifiers flag"), HasIgnoreAccessSpecifiersFlag(Registry, PrivateFieldPath));

		FPathData OwnerClassData;
		TestTrue(TEXT("Owner class is in EpicInternal scope"), Registry.TryGetPathData(OwnerClassPath, OwnerClassData) && EnumHasAnyFlags(OwnerClassData.Flags, EFlags::EpicInternalScope));
		TestTrue(TEXT("Flagged private field readable from its own class"), Registry.CanRead(OwnerClassPath, EditableFieldPath));
		TestTrue(TEXT("Flagged epic_internal field readable from its own class"), Registry.CanRead(OwnerClassPath, EngineWrittenFieldPath));
		TestFalse(TEXT("Untagged private field unreadable from a foreign module"), Registry.CanRead(ForeignModulePath, PrivateFieldPath));
		// The flag is for editor access providers and data validation to act on; registry access keeps the declared specifier
		TestFalse(TEXT("Flagged private field still unreadable from a foreign module"), Registry.CanRead(ForeignModulePath, EditableFieldPath));
		TestFalse(TEXT("Flagged epic_internal field still unreadable from a foreign module"), Registry.CanRead(ForeignModulePath, EngineWrittenFieldPath));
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

	auto LoadedHasIgnoreAccessSpecifiersFlag = [&EditableFieldPath, &EngineWrittenFieldPath](const FRegistryBuilder& Loaded)
		{
			FRegistryBuilder::FPathDesc EditableDesc;
			FRegistryBuilder::FPathDesc EngineWrittenDesc;
			return Loaded.Find(EditableFieldPath, EditableDesc) && EnumHasAnyFlags(EditableDesc.Flags, EFlags::IgnoreAccessSpecifiers)
				&& Loaded.Find(EngineWrittenFieldPath, EngineWrittenDesc) && EnumHasAnyFlags(EngineWrittenDesc.Flags, EFlags::IgnoreAccessSpecifiers);
		};

	TestTrue(TEXT("IgnoreAccessSpecifiers flag kept when editor-only data is kept"), LoadedHasIgnoreAccessSpecifiersFlag(RoundTrip(false)));
	// Cooked editors load payloads saved with editor-only data filtered
	TestTrue(TEXT("IgnoreAccessSpecifiers flag kept when editor-only data is filtered"), LoadedHasIgnoreAccessSpecifiersFlag(RoundTrip(true)));
}

void FVersePathRegistryTestsBase::RunIgnoreConstructorAccessSpecifierTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	/*
		Owner := module:
			@ignore_constructor_access_specifier
			FactoryClass<internal> := class<internal> {}
			FactorySubclass<public> := class<internal>(FactoryClass) {}   # inherits the attribute; the injector bakes the flag onto its path
			UnbakedSubclass<public> := class<internal>(FactoryClass) {}   # same shape registered WITHOUT the flag: the registry does not walk ClassSuper
			@ignore_constructor_access_specifier
			AbstractFactoryClass<public> := class<abstract><internal> {}
			PlainClass<public> := class<internal> {}
		Foreign := module {}
	*/
	const FStrongVersePath OwnerModulePath("/example.com/Owner");
	const FStrongVersePath FactoryClassPath("/example.com/Owner/FactoryClass");
	const FStrongVersePath FactorySubclassPath("/example.com/Owner/FactorySubclass");
	const FStrongVersePath UnbakedSubclassPath("/example.com/Owner/UnbakedSubclass");
	const FStrongVersePath AbstractFactoryClassPath("/example.com/Owner/AbstractFactoryClass");
	const FStrongVersePath PlainClassPath("/example.com/Owner/PlainClass");
	const FStrongVersePath ForeignModulePath("/example.com/Foreign");

	FRegistryBuilder Builder(TEXT("Owner"));
	Builder.RegisterPath({ .Path = OwnerModulePath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Builder.RegisterPath({ .Path = FactoryClassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal, .ConstructorAccess = EAccess::Internal, .Flags = EFlags::IgnoreConstructorAccessSpecifier });
	Builder.RegisterPath({ .Path = FactorySubclassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Internal, .ClassSuper = FactoryClassPath, .Flags = EFlags::IgnoreConstructorAccessSpecifier });
	Builder.RegisterPath({ .Path = UnbakedSubclassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Internal, .ClassSuper = FactoryClassPath });
	Builder.RegisterPath({ .Path = AbstractFactoryClassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Internal, .Flags = EFlags::Abstract | EFlags::IgnoreConstructorAccessSpecifier });
	Builder.RegisterPath({ .Path = PlainClassPath, .Parent = OwnerModulePath, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ConstructorAccess = EAccess::Internal });
	Builder.RegisterPath({ .Path = ForeignModulePath, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	auto HasIgnoreConstructorAccessSpecifierFlag = [](const FVersePathRegistry& Registry, const FWeakVersePath Path)
		{
			FPathData PathData;
			return Registry.TryGetPathData(Path, PathData) && PathData.IsIgnoreConstructorAccessSpecifier();
		};

	{
		FVersePathRegistry Registry;
		Registry.RegisterPackagePaths(Builder);

		TestTrue(TEXT("IgnoreConstructorAccessSpecifier flag survives registration"), HasIgnoreConstructorAccessSpecifierFlag(Registry, FactoryClassPath));
		TestTrue(TEXT("Subclass carries the IgnoreConstructorAccessSpecifier flag the injector baked onto it"), HasIgnoreConstructorAccessSpecifierFlag(Registry, FactorySubclassPath));
		TestFalse(TEXT("Subclass registered without the flag does not inherit it through ClassSuper"), HasIgnoreConstructorAccessSpecifierFlag(Registry, UnbakedSubclassPath));
		TestFalse(TEXT("Untagged sibling has no IgnoreConstructorAccessSpecifier flag"), HasIgnoreConstructorAccessSpecifierFlag(Registry, PlainClassPath));

		TestTrue(TEXT("Untagged internal class constructable from its own module"), Registry.CanConstruct(OwnerModulePath, PlainClassPath));
		TestFalse(TEXT("Untagged internal class not constructable from a foreign module"), Registry.CanConstruct(ForeignModulePath, PlainClassPath));
		TestTrue(TEXT("IgnoreConstructorAccessSpecifier internal class constructable from a foreign module"), Registry.CanConstruct(ForeignModulePath, FactoryClassPath));
		TestTrue(TEXT("Subclass of an IgnoreConstructorAccessSpecifier class constructable from a foreign module"), Registry.CanConstruct(ForeignModulePath, FactorySubclassPath));
		TestFalse(TEXT("Registry does not walk ClassSuper: unbaked subclass not constructable from a foreign module"), Registry.CanConstruct(ForeignModulePath, UnbakedSubclassPath));
		TestFalse(TEXT("Abstract IgnoreConstructorAccessSpecifier class still not constructable"), Registry.CanConstruct(ForeignModulePath, AbstractFactoryClassPath));
		// Only the constructor access specifier is waived
		TestFalse(TEXT("IgnoreConstructorAccessSpecifier internal class still unreadable from a foreign module"), Registry.CanRead(ForeignModulePath, FactoryClassPath));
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

	auto LoadedHasIgnoreConstructorAccessSpecifierFlag = [&FactoryClassPath](const FRegistryBuilder& Loaded)
		{
			FRegistryBuilder::FPathDesc PathDesc;
			return Loaded.Find(FactoryClassPath, PathDesc) && EnumHasAnyFlags(PathDesc.Flags, EFlags::IgnoreConstructorAccessSpecifier);
		};

	TestTrue(TEXT("IgnoreConstructorAccessSpecifier flag kept when editor-only data is kept"), LoadedHasIgnoreConstructorAccessSpecifierFlag(RoundTrip(false)));
	// Cooked editors load payloads saved with editor-only data filtered
	TestTrue(TEXT("IgnoreConstructorAccessSpecifier flag kept when editor-only data is filtered"), LoadedHasIgnoreConstructorAccessSpecifierFlag(RoundTrip(true)));
}

// =====================================================================================================
// Ancestor, parent, and derived-data parity
// =====================================================================================================

void FVersePathRegistryTestsBase::RunDerivedDataParityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	FVersePathRegistry Registry;

	auto Add = [](FRegistryBuilder& Builder, const FUtf8StringView Path, const FUtf8StringView Parent, EPathKind Kind, FStrongVersePath Super = {})
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (!Parent.IsEmpty()) { Desc.Parent = FStrongVersePath(Parent); }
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
		Add(Builder, "/verse.org", nullptr, EPathKind::Module);
		Add(Builder, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(Builder, "/verse.org/M/N", "/verse.org/M", EPathKind::Module);
		Add(Builder, "/verse.org/M/N/Base", "/verse.org/M/N", EPathKind::Class);
		Add(Builder, "/verse.org/M/N/Base/field", "/verse.org/M/N/Base", EPathKind::Data);
		Add(Builder, "/verse.org/M/N/Base/fn", "/verse.org/M/N/Base", EPathKind::Function);
		Add(Builder, "/verse.org/M/N/Iface", "/verse.org/M/N", EPathKind::Interface);
		Add(Builder, "/verse.org/M/N/Iface/imethod", "/verse.org/M/N/Iface", EPathKind::Function);
		Add(Builder, "/verse.org/M/N/Sub", "/verse.org/M/N", EPathKind::Class, FStrongVersePath("/verse.org/M/N/Base"));
		Add(Builder, "/verse.org/M/topData", "/verse.org/M", EPathKind::Data);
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
			TestEqual(TEXT("baked non-public ancestor matches raw walk"),
				Reg.GetNonPublicAncestorNoLock(Index), Reg.GetNonPublicAncestorRawNoLock(Index));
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
	//   (e) cull a subtree                       -> RemovedHandlesToPath non-empty (only the remaining paths are re-checked).
	//
	// A fresh registry per case keeps each affected-set in isolation so a parity failure points at exactly one path.

	// Base hierarchy shared by (b)-(e): nested modules, a class C with data+function members (the subtree we mutate),
	// an interface with a member, and data directly under a module.
	auto PopulateBase = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, "/e", nullptr, EPathKind::Module);
		Add(Builder, "/e/A", "/e", EPathKind::Module);
		Add(Builder, "/e/A/B", "/e/A", EPathKind::Module);
		Add(Builder, "/e/A/B/C", "/e/A/B", EPathKind::Class);
		Add(Builder, "/e/A/B/C/d", "/e/A/B/C", EPathKind::Data);
		Add(Builder, "/e/A/B/C/f", "/e/A/B/C", EPathKind::Function);
		Add(Builder, "/e/A/B/I", "/e/A/B", EPathKind::Interface);
		Add(Builder, "/e/A/B/I/m", "/e/A/B/I", EPathKind::Function);
		Add(Builder, "/e/A/other", "/e/A", EPathKind::Data);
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
		Add(B1, "/e/A/B/C/d2", "/e/A/B/C", EPathKind::Data);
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
		Add(B1, "/e", nullptr, EPathKind::Module);
		Add(B1, "/e/A", "/e", EPathKind::Module);
		Add(B1, "/e/A/B", "/e/A", EPathKind::Module);
		Add(B1, "/e/A/B/C", "/e/A/B", EPathKind::Module); // Class -> Module
		Add(B1, "/e/A/B/C/d", "/e/A/B/C", EPathKind::Data);
		Add(B1, "/e/A/B/C/f", "/e/A/B/C", EPathKind::Function);
		Add(B1, "/e/A/B/I", "/e/A/B", EPathKind::Interface);
		Add(B1, "/e/A/B/I/m", "/e/A/B/I", EPathKind::Function);
		Add(B1, "/e/A/other", "/e/A", EPathKind::Data);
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
		Add(B1, "/e", nullptr, EPathKind::Module);
		Add(B1, "/e/A", "/e", EPathKind::Module);
		Add(B1, "/e/A/B", "/e/A", EPathKind::Module);
		Add(B1, "/e/A/D", "/e/A", EPathKind::Module);      // new parent
		Add(B1, "/e/A/B/C", "/e/A/D", EPathKind::Class);   // C moved under D
		Add(B1, "/e/A/B/C/d", "/e/A/B/C", EPathKind::Data);
		Add(B1, "/e/A/B/C/f", "/e/A/B/C", EPathKind::Function);
		Add(B1, "/e/A/B/I", "/e/A/B", EPathKind::Interface);
		Add(B1, "/e/A/B/I/m", "/e/A/B/I", EPathKind::Function);
		Add(B1, "/e/A/other", "/e/A", EPathKind::Data);
		Reg.RegisterPackagePaths(B1);
		CheckParity(Reg);
	}

	// (e) Re-register omitting the whole class-C subtree (C, d, f are culled). Every remaining live index must still match
	// its raw walk.
	{
		FVersePathRegistry Reg;
		FRegistryBuilder B0(TEXT("Evolve"));
		PopulateBase(B0);
		Reg.RegisterPackagePaths(B0);
		CheckParity(Reg);

		FRegistryBuilder B1(TEXT("Evolve"));
		Add(B1, "/e", nullptr, EPathKind::Module);
		Add(B1, "/e/A", "/e", EPathKind::Module);
		Add(B1, "/e/A/B", "/e/A", EPathKind::Module);
		Add(B1, "/e/A/B/I", "/e/A/B", EPathKind::Interface);
		Add(B1, "/e/A/B/I/m", "/e/A/B/I", EPathKind::Function);
		Add(B1, "/e/A/other", "/e/A", EPathKind::Data);
		Reg.RegisterPackagePaths(B1);
		CheckParity(Reg);
	}
}

void FVersePathRegistryTestsBase::RunAncestorParityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	auto Add = [](FRegistryBuilder& Builder, const FUtf8StringView Path, const FUtf8StringView Parent, EPathKind Kind)
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (!Parent.IsEmpty()) { Desc.Parent = FStrongVersePath(Parent); }
		Desc.Kind = Kind;
		Desc.ReadAccess = EAccess::Internal;
		TestTrue(TEXT("ancestor parity path registers"), Builder.RegisterPath(Desc));
	};

	// Verifies, for every ordered pair (Ctx, Tgt) of  indices, that:
	//   (a) the raw upward walk agrees with an independent ancestor-set oracle (Tgt is on Ctx's parent chain);
	//   (b) with the labels forced invalid, the public IsModuleSameOrChildOfNoLock falls back to and equals the raw walk;
	//   (c) after a rebuild, the O(1) interval test equals the raw walk (and the oracle).
	auto CheckAncestorParity = [this](FVersePathRegistry& Reg)
	{
		// Guard against a silently-empty registry making the pair loop vacuous.
		TestTrue(TEXT("ancestor registry is non-empty"), Reg.Num() > 0);

		TArray<uint32> Live;
		for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : Reg.PathToPathDataIndex)
		{
			Live.Add(Pair.Value);
		}

		// Independent oracle: collect Ctx's full ancestors-or-self set by following Parent handles, then membership-test.
		// Structurally distinct from the raw early-return loop, and correct for any topology (including reparented nodes
		// whose path string no longer reflects their parent).
		auto OracleIsAncestorOrSelf = [&Reg](uint32 Ctx, uint32 Tgt)
		{
			TSet<uint32> AncestorsOrSelf;
			uint32 Cur = Ctx;
			while (Cur != FPathHandle::Null.Index && !AncestorsOrSelf.Contains(Cur))
			{
				AncestorsOrSelf.Add(Cur);
				Cur = Reg.PathDatas[Cur].Parent.Index;
			}
			return AncestorsOrSelf.Contains(Tgt);
		};

		// (a) raw walk == oracle.
		for (const uint32 Ctx : Live)
		{
			for (const uint32 Tgt : Live)
			{
				TestTrue(TEXT("raw walk matches ancestor-set oracle"),
					Reg.IsModuleSameOrChildOfRawNoLock(Ctx, Tgt) == OracleIsAncestorOrSelf(Ctx, Tgt));
			}
		}

		// (b) labels forced invalid -> public entry equals the raw walk (fallback path).
		Reg.bIntervalLabelsValid = false;
		for (const uint32 Ctx : Live)
		{
			for (const uint32 Tgt : Live)
			{
				TestTrue(TEXT("invalid-label fallback equals raw walk"),
					Reg.IsModuleSameOrChildOfNoLock(Ctx, Tgt) == Reg.IsModuleSameOrChildOfRawNoLock(Ctx, Tgt));
			}
		}

		// (c) after a rebuild, the O(1) interval test equals both the raw walk and the oracle.
		Reg.RebuildIntervalLabelsNoLock();
		TestTrue(TEXT("labels valid after rebuild"), Reg.bIntervalLabelsValid);
		for (const uint32 Ctx : Live)
		{
			for (const uint32 Tgt : Live)
			{
				const bool bInterval = Reg.IsModuleSameOrChildOfNoLock(Ctx, Tgt);
				TestTrue(TEXT("interval test equals raw walk"),
					bInterval == Reg.IsModuleSameOrChildOfRawNoLock(Ctx, Tgt));
				TestTrue(TEXT("interval test equals ancestor-set oracle"),
					bInterval == OracleIsAncestorOrSelf(Ctx, Tgt));
			}
		}
	};

	// Varied forest: nested modules several deep, multiple branches, a class with data/function members, a subclass,
	// an interface with a member, and data directly under a module.
	auto PopulateForest = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, "/verse.org", nullptr, EPathKind::Module);
		Add(Builder, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(Builder, "/verse.org/M/N", "/verse.org/M", EPathKind::Module);
		Add(Builder, "/verse.org/M/N/P", "/verse.org/M/N", EPathKind::Module);
		Add(Builder, "/verse.org/M/N/P/Base", "/verse.org/M/N/P", EPathKind::Class);
		Add(Builder, "/verse.org/M/N/P/Base/field", "/verse.org/M/N/P/Base", EPathKind::Data);
		Add(Builder, "/verse.org/M/N/P/Base/fn", "/verse.org/M/N/P/Base", EPathKind::Function);
		Add(Builder, "/verse.org/M/N/Iface", "/verse.org/M/N", EPathKind::Interface);
		Add(Builder, "/verse.org/M/N/Iface/imethod", "/verse.org/M/N/Iface", EPathKind::Function);
		// A second branch under M to exercise disjoint (non-ancestor) subtrees.
		Add(Builder, "/verse.org/M/Q", "/verse.org/M", EPathKind::Module);
		Add(Builder, "/verse.org/M/Q/R", "/verse.org/M/Q", EPathKind::Module);
		Add(Builder, "/verse.org/M/Q/R/data", "/verse.org/M/Q/R", EPathKind::Data);
		// A second root tree entirely.
		Add(Builder, "/other.com", nullptr, EPathKind::Module);
		Add(Builder, "/other.com/S", "/other.com", EPathKind::Module);
		Add(Builder, "/other.com/S/T", "/other.com/S", EPathKind::Module);
		Add(Builder, "/verse.org/M/topData", "/verse.org/M", EPathKind::Data);
	};

	// Initial registration.
	FVersePathRegistry Registry;
	FRegistryBuilder Builder(TEXT("AncestorPkg"));
	PopulateForest(Builder);
	Registry.RegisterPackagePaths(Builder);
	CheckAncestorParity(Registry);

	// Mutation 1: add a child under the existing class (AddedHandles non-empty, incremental bake invalidates labels).
	{
		FRegistryBuilder B(TEXT("AncestorPkg"));
		PopulateForest(B);
		Add(B, "/verse.org/M/N/P/Base/field2", "/verse.org/M/N/P/Base", EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckAncestorParity(Registry);
	}

	// Mutation 2: reparent -- move submodule /verse.org/M/N (and its subtree) to live directly under /verse.org
	// as /verse.org/N2, with new path strings so the hierarchy is natural. Re-check all pairs.
	{
		FRegistryBuilder B(TEXT("AncestorPkg"));
		Add(B, "/verse.org", nullptr, EPathKind::Module);
		Add(B, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(B, "/verse.org/N2", "/verse.org", EPathKind::Module);              // moved up
		Add(B, "/verse.org/N2/P", "/verse.org/N2", EPathKind::Module);
		Add(B, "/verse.org/N2/P/Base", "/verse.org/N2/P", EPathKind::Class);
		Add(B, "/verse.org/N2/P/Base/field", "/verse.org/N2/P/Base", EPathKind::Data);
		Add(B, "/verse.org/M/Q", "/verse.org/M", EPathKind::Module);
		Add(B, "/verse.org/M/Q/R", "/verse.org/M/Q", EPathKind::Module);
		Registry.RegisterPackagePaths(B);
		CheckAncestorParity(Registry);
	}

	// Mutation 3: cull -- re-register omitting the /verse.org/M/Q subtree (RemovedHandlesToPath non-empty).
	{
		FRegistryBuilder B(TEXT("AncestorPkg"));
		Add(B, "/verse.org", nullptr, EPathKind::Module);
		Add(B, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(B, "/verse.org/N2", "/verse.org", EPathKind::Module);
		Add(B, "/verse.org/N2/P", "/verse.org/N2", EPathKind::Module);
		Add(B, "/verse.org/N2/P/Base", "/verse.org/N2/P", EPathKind::Class);
		Registry.RegisterPackagePaths(B);
		CheckAncestorParity(Registry);
	}
}

void FVersePathRegistryTestsBase::RunClassAncestorParityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	auto Add = [](FRegistryBuilder& Builder, const FUtf8StringView Path, const FUtf8StringView Parent, EPathKind Kind, FStrongVersePath Super = {})
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (!Parent.IsEmpty()) { Desc.Parent = FStrongVersePath(Parent); }
		Desc.Kind = Kind;
		Desc.ReadAccess = EAccess::Internal;
		if (Super.IsValidHandle()) { Desc.ClassSuper = Super; }
		TestTrue(TEXT("class ancestor parity path registers"), Builder.RegisterPath(Desc));
	};

	// Verifies, for every ordered pair (Ctx, Tgt) of live class indices, that:
	//   (a) the raw upward ClassSuper walk agrees with an independent super-set oracle (Tgt is on Ctx's super chain);
	//   (b) with the labels forced invalid, the public IsClassNoLock falls back to and equals the raw walk;
	//   (c) after a rebuild, the O(1) class interval test equals the raw walk (and the oracle).
	// IsClassNoLock(Ctx, Tgt) means "Tgt is a super-ancestor-or-equal of Ctx".
	auto CheckClassAncestorParity = [this](FVersePathRegistry& Reg)
	{
		// Guard against a silently-empty registry making the pair loop vacuous.
		TestTrue(TEXT("class ancestor registry is non-empty"), Reg.Num() > 0);

		// IsClassNoLock is only ever called with class indices, so the parity sweep is restricted to live classes.
		TArray<uint32> Classes;
		for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : Reg.PathToPathDataIndex)
		{
			if (Reg.PathDatas[Pair.Value].Kind == EPathKind::Class)
			{
				Classes.Add(Pair.Value);
			}
		}
		TestTrue(TEXT("class set is non-empty"), Classes.Num() > 0);

		// Independent oracle: collect Ctx's full super-ancestors-or-self set by following ClassSuper handles, then
		// membership-test. Structurally distinct from the raw early-return loop and correct for any topology.
		auto OracleIsSuperOrSelf = [&Reg](uint32 Ctx, uint32 Tgt)
		{
			TSet<uint32> SupersOrSelf;
			uint32 Cur = Ctx;
			while (Cur != FPathHandle::Null.Index && !SupersOrSelf.Contains(Cur))
			{
				SupersOrSelf.Add(Cur);
				Cur = Reg.PathDatas[Cur].ClassSuper.Index;
			}
			return SupersOrSelf.Contains(Tgt);
		};

		// (a) raw walk == oracle.
		for (const uint32 Ctx : Classes)
		{
			for (const uint32 Tgt : Classes)
			{
				TestTrue(TEXT("class raw walk matches super-set oracle"),
					Reg.IsClassRawNoLock(Ctx, Tgt) == OracleIsSuperOrSelf(Ctx, Tgt));
			}
		}

		// (b) labels forced invalid -> public entry equals the raw walk (fallback path).
		Reg.bIntervalLabelsValid = false;
		for (const uint32 Ctx : Classes)
		{
			for (const uint32 Tgt : Classes)
			{
				TestTrue(TEXT("class invalid-label fallback equals raw walk"),
					Reg.IsClassNoLock(Ctx, Tgt) == Reg.IsClassRawNoLock(Ctx, Tgt));
			}
		}

		// (c) after a rebuild, the O(1) interval test equals both the raw walk and the oracle.
		Reg.RebuildIntervalLabelsNoLock();
		TestTrue(TEXT("labels valid after rebuild"), Reg.bIntervalLabelsValid);
		for (const uint32 Ctx : Classes)
		{
			for (const uint32 Tgt : Classes)
			{
				const bool bInterval = Reg.IsClassNoLock(Ctx, Tgt);
				TestTrue(TEXT("class interval test equals raw walk"),
					bInterval == Reg.IsClassRawNoLock(Ctx, Tgt));
				TestTrue(TEXT("class interval test equals super-set oracle"),
					bInterval == OracleIsSuperOrSelf(Ctx, Tgt));
			}
		}
	};

	// Varied class hierarchy: a multi-level single-inheritance chain A<-B<-C<-D, multiple subclasses sharing a super (B2,
	// B3 also derive from A), a subclass under a different module (crosses module boundaries), standalone non-inheriting
	// classes (class-forest roots with no subclasses), plus non-class members so non-class indices are naturally excluded.
	auto PopulateClasses = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, "/verse.org", nullptr, EPathKind::Module);
		Add(Builder, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(Builder, "/verse.org/M/A", "/verse.org/M", EPathKind::Class);
		Add(Builder, "/verse.org/M/B", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/A"));
		Add(Builder, "/verse.org/M/C", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/B"));
		Add(Builder, "/verse.org/M/D", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/C"));
		Add(Builder, "/verse.org/M/B2", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/A"));
		Add(Builder, "/verse.org/M/B3", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/A"));
		Add(Builder, "/verse.org/N", "/verse.org", EPathKind::Module);
		Add(Builder, "/verse.org/N/E", "/verse.org/N", EPathKind::Class, FStrongVersePath("/verse.org/M/C"));
		Add(Builder, "/verse.org/M/Solo", "/verse.org/M", EPathKind::Class);
		Add(Builder, "/verse.org/N/Solo2", "/verse.org/N", EPathKind::Class);
		// Non-class members (a field under a class, and an interface) so the sweep's class filter is exercised.
		Add(Builder, "/verse.org/M/A/field", "/verse.org/M/A", EPathKind::Data);
		Add(Builder, "/verse.org/M/Iface", "/verse.org/M", EPathKind::Interface);
	};

	// Initial registration.
	FVersePathRegistry Registry;
	FRegistryBuilder Builder(TEXT("ClassAncestorPkg"));
	PopulateClasses(Builder);
	Registry.RegisterPackagePaths(Builder);
	CheckClassAncestorParity(Registry);

	// Mutation 1: add a subclass under the deepest class D (AddedHandles non-empty, incremental bake invalidates labels).
	{
		FRegistryBuilder B(TEXT("ClassAncestorPkg"));
		PopulateClasses(B);
		Add(B, "/verse.org/M/DSub", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/D"));
		Registry.RegisterPackagePaths(B);
		CheckClassAncestorParity(Registry);
	}

	// Mutation 2: reparent in the inheritance tree -- change B2's super from A to C (its own data changes -> UpdatedHandle).
	{
		FRegistryBuilder B(TEXT("ClassAncestorPkg"));
		Add(B, "/verse.org", nullptr, EPathKind::Module);
		Add(B, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(B, "/verse.org/M/A", "/verse.org/M", EPathKind::Class);
		Add(B, "/verse.org/M/B", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/A"));
		Add(B, "/verse.org/M/C", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/B"));
		Add(B, "/verse.org/M/D", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/C"));
		Add(B, "/verse.org/M/B2", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/C")); // reparented A -> C
		Add(B, "/verse.org/M/B3", "/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/A"));
		Registry.RegisterPackagePaths(B);
		CheckClassAncestorParity(Registry);
	}

	// Mutation 3: cull a leaf subclass (D) by re-registering without it (RemovedHandlesToPath non-empty).
	{
		FRegistryBuilder B(TEXT("ClassAncestorPkg"));
		Add(B, "/verse.org", nullptr, EPathKind::Module);
		Add(B, "/verse.org/M", "/verse.org", EPathKind::Module);
		Add(B, "/verse.org/M/A","/verse.org/M", EPathKind::Class);
		Add(B, "/verse.org/M/B","/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/A"));
		Add(B, "/verse.org/M/C","/verse.org/M", EPathKind::Class, FStrongVersePath("/verse.org/M/B"));
		Registry.RegisterPackagePaths(B);
		CheckClassAncestorParity(Registry);
	}

	// Mutation 4: unregister + re-register the whole hierarchy (frees every slot, then reuses recycled FreeList indices).
	{
		Registry.UnregisterPackagePaths(TEXT("ClassAncestorPkg"));
		FRegistryBuilder B(TEXT("ClassAncestorPkg2"));
		PopulateClasses(B);
		Registry.RegisterPackagePaths(B);
		CheckClassAncestorParity(Registry);
	}
}

void FVersePathRegistryTestsBase::RunNonPublicAncestorParityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Lets a path declare its Read, Constructor and Write access and their scope lists.
	auto Add = [](FRegistryBuilder& Builder, const FUtf8StringView Path, const FUtf8StringView Parent, EPathKind Kind,
		EAccess Read = EAccess::Internal, EAccess Ctor = EAccess::Internal,
		TArray<FStrongVersePath> ReadScopes = {}, TArray<FStrongVersePath> CtorScopes = {},
		EAccess Write = EAccess::Private)
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (!Parent.IsEmpty()) { Desc.Parent = FStrongVersePath(Parent); }
		Desc.Kind = Kind;
		Desc.ReadAccess = Read;
		Desc.WriteAccess = Write;
		Desc.ConstructorAccess = Ctor;
		Desc.ReadScopeAccessPaths = MoveTemp(ReadScopes);
		Desc.ConstructorScopeAccessPaths = MoveTemp(CtorScopes);
		TestTrue(TEXT("non-public ancestor parity path registers"), Builder.RegisterPath(Desc));
	};

	// Verifies, for every live index, that the baked BakedNonPublicAncestor equals the raw strict-ancestor walk, and that the raw
	// walk equals an independent oracle. Set by any check, since some mutations leave no public node between a path and its
	// nearest non-public ancestor.
	bool bAnySkipsPublicParent = false;
	auto CheckParity = [this, &bAnySkipsPublicParent](FVersePathRegistry& Reg)
	{
		TestTrue(TEXT("non-public ancestor registry is non-empty"), Reg.Num() > 0);

		auto OracleNonPublicAncestor = [&Reg](uint32 Index)
		{
			TSet<uint32> Seen;
			FPathHandle H = Reg.PathDatas[Index].Parent;
			while (Reg.IsValidHandleNoLock(H) && !Seen.Contains(H.Index))
			{
				Seen.Add(H.Index);
				if (Reg.PathDatas[H.Index].ReadAccess != EAccess::Public)
				{
					return H.Index;
				}
				H = Reg.PathDatas[H.Index].Parent;
			}
			return FPathHandle::Null.Index;
		};

		bool bAnyNonPublic = false;
		bool bAnyNone = false;
		for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : Reg.PathToPathDataIndex)
		{
			const uint32 Index = Pair.Value;
			const uint32 RawNonPublic = Reg.GetNonPublicAncestorRawNoLock(Index);
			TestTrue(TEXT("raw non-public ancestor matches independent oracle"), RawNonPublic == OracleNonPublicAncestor(Index));
			TestTrue(TEXT("baked non-public ancestor matches raw walk"), Reg.BakedNonPublicAncestor[Index] == RawNonPublic);
			const FPathHandle Parent = Reg.PathDatas[Index].Parent;
			bAnySkipsPublicParent |= RawNonPublic != FPathHandle::Null.Index && Reg.IsValidHandleNoLock(Parent) && Parent.Index != RawNonPublic;
			bAnyNonPublic |= RawNonPublic != FPathHandle::Null.Index;
			bAnyNone |= RawNonPublic == FPathHandle::Null.Index;
		}
		// Guard against a degenerate forest making either outcome vacuous.
		TestTrue(TEXT("some live node has a non-public ancestor"), bAnyNonPublic);
		TestTrue(TEXT("some live node has no non-public ancestor"), bAnyNone);
	};

	auto IndexOf = [](FVersePathRegistry& Reg, const FUtf8StringView Path)
	{
		return Reg.FindPath(FStrongVersePath(Path)).Index;
	};

	// Base forest: internal modules and classes, classes scoped for read, construction and write, and public classes that a
	// descendant's nearest non-public ancestor skips past. /g/Ref is the module the scoped grants name.
	auto PopulateBase = [&Add](FRegistryBuilder& Builder)
	{
		Add(Builder, "/g", nullptr, EPathKind::Module);
		Add(Builder, "/g/Ref", "/g", EPathKind::Module);
		Add(Builder, "/g/Ref/fn", "/g/Ref", EPathKind::Function);
		Add(Builder, "/g/NoScope", "/g", EPathKind::Module);
		Add(Builder, "/g/NoScope/A", "/g/NoScope", EPathKind::Class);
		Add(Builder, "/g/NoScope/A/m", "/g/NoScope/A", EPathKind::Data);
		Add(Builder, "/g/Deep", "/g", EPathKind::Module);
		Add(Builder, "/g/Deep/S", "/g/Deep", EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath("/g/Ref") });
		Add(Builder, "/g/Deep/S/d", "/g/Deep/S", EPathKind::Data);
		Add(Builder, "/g/Deep/S/g2", "/g/Deep/S", EPathKind::Function);
		Add(Builder, "/g/Ctor", "/g", EPathKind::Module);
		Add(Builder, "/g/Ctor/K", "/g/Ctor", EPathKind::Class, EAccess::Public, EAccess::Scoped,
			{}, { FStrongVersePath("/g/Ref") });
		Add(Builder, "/g/Ctor/K/inner", "/g/Ctor/K", EPathKind::Class, EAccess::Public);
		Add(Builder, "/g/Ctor/K/inner/x", "/g/Ctor/K/inner", EPathKind::Data);
		Add(Builder, "/g/Write", "/g", EPathKind::Module);
		Add(Builder, "/g/Write/W", "/g/Write", EPathKind::Class, EAccess::Public, EAccess::Internal,
			{}, {}, EAccess::Scoped);
		Add(Builder, "/g/Write/W/w", "/g/Write/W", EPathKind::Data);
		Add(Builder, "/g/Plain", "/g", EPathKind::Module);
		Add(Builder, "/g/Plain/P", "/g/Plain", EPathKind::Class);
		Add(Builder, "/g/Plain/P/q", "/g/Plain/P", EPathKind::Data);
	};

	// Initial registration.
	FVersePathRegistry Registry;
	FRegistryBuilder Builder(TEXT("NonPublicAncestorPkg"));
	PopulateBase(Builder);
	Registry.RegisterPackagePaths(Builder);
	CheckParity(Registry);
	TestEqual(TEXT("x skips its public enclosing classes to the internal module"), Registry.BakedNonPublicAncestor[IndexOf(Registry, "/g/Ctor/K/inner/x")], IndexOf(Registry, "/g/Ctor"));

	// From FN 42.00 a scoped definition doesn't grant the internal definitions inside it to the modules it names.
	TestFalse(TEXT("far-internal read is denied"),
		Registry.CanRead(FStrongVersePath("/g/Ref"), FStrongVersePath("/g/NoScope/A/m")));
	TestFalse(TEXT("scoped-miss read is denied"),
		Registry.CanRead(FStrongVersePath("/g/NoScope"), FStrongVersePath("/g/Deep/S")));
	TestTrue(TEXT("a read-scoped class grants the module it names"),
		Registry.CanRead(FStrongVersePath("/g/Ref"), FStrongVersePath("/g/Deep/S")));
	TestFalse(TEXT("a read-scoped class doesn't grant its internal data to the module it names"),
		Registry.CanRead(FStrongVersePath("/g/Ref"), FStrongVersePath("/g/Deep/S/d")));
	TestFalse(TEXT("a constructor-scoped class doesn't grant constructing its internal inner class to the module it names"),
		Registry.CanConstruct(FStrongVersePath("/g/Ref"), FStrongVersePath("/g/Ctor/K/inner")));

	// Mutation (add): a new data child under the scoped class S takes S as its nearest non-public ancestor.
	{
		FRegistryBuilder B(TEXT("NonPublicAncestorPkg"));
		PopulateBase(B);
		Add(B, "/g/Deep/S/d2", "/g/Deep/S", EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckParity(Registry);
		TestEqual(TEXT("added d2 has S as its nearest non-public ancestor"), Registry.BakedNonPublicAncestor[IndexOf(Registry, "/g/Deep/S/d2")], IndexOf(Registry, "/g/Deep/S"));
	}

	// Mutation (update to public): flip /g/Plain/P from Internal to Public. Its unchanged descendant q now skips P, so the updated
	// node's whole subtree has to be re-baked.
	{
		FRegistryBuilder B(TEXT("NonPublicAncestorPkg"));
		PopulateBase(B);
		Add(B, "/g/Plain/P", "/g/Plain", EPathKind::Class, EAccess::Public);
		Registry.RegisterPackagePaths(B);
		CheckParity(Registry);
		TestEqual(TEXT("q skips P once P is public"), Registry.BakedNonPublicAncestor[IndexOf(Registry, "/g/Plain/P/q")], IndexOf(Registry, "/g/Plain"));
	}

	// Mutation (update to non-public): flip /g/Ctor/K/inner from Public to Internal, so its descendant x stops at inner. P stays
	// public as in the previous state.
	{
		FRegistryBuilder B(TEXT("NonPublicAncestorPkg"));
		PopulateBase(B);
		Add(B, "/g/Plain/P", "/g/Plain", EPathKind::Class, EAccess::Public);
		Add(B, "/g/Ctor/K/inner", "/g/Ctor/K", EPathKind::Class, EAccess::Internal);
		Registry.RegisterPackagePaths(B);
		CheckParity(Registry);
		TestEqual(TEXT("x stops at inner once inner is internal"), Registry.BakedNonPublicAncestor[IndexOf(Registry, "/g/Ctor/K/inner/x")], IndexOf(Registry, "/g/Ctor/K/inner"));
	}

	// Mutation (reparent): move the NoScope class A (and its data m) under the public class K. A now skips K to the internal module.
	{
		FRegistryBuilder B(TEXT("NonPublicAncestorPkg"));
		Add(B, "/g", nullptr, EPathKind::Module);
		Add(B, "/g/Ref", "/g", EPathKind::Module);
		Add(B, "/g/Ref/fn", "/g/Ref", EPathKind::Function);
		Add(B, "/g/NoScope", "/g", EPathKind::Module);
		Add(B, "/g/Deep", "/g", EPathKind::Module);
		Add(B, "/g/Deep/S", "/g/Deep", EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath("/g/Ref") });
		Add(B, "/g/Deep/S/d", "/g/Deep/S", EPathKind::Data);
		Add(B, "/g/Deep/S/g2", "/g/Deep/S", EPathKind::Function);
		Add(B, "/g/Ctor", "/g", EPathKind::Module);
		Add(B, "/g/Ctor/K", "/g/Ctor", EPathKind::Class, EAccess::Public, EAccess::Scoped,
			{}, { FStrongVersePath("/g/Ref") });
		Add(B, "/g/Ctor/K/inner", "/g/Ctor/K", EPathKind::Class, EAccess::Public);
		Add(B, "/g/Ctor/K/inner/x", "/g/Ctor/K/inner", EPathKind::Data);
		Add(B, "/g/Ctor/K/A", "/g/Ctor/K", EPathKind::Class);
		Add(B, "/g/Ctor/K/A/m", "/g/Ctor/K/A", EPathKind::Data);
		Add(B, "/g/Plain", "/g", EPathKind::Module);
		Add(B, "/g/Plain/P", "/g/Plain", EPathKind::Class);
		Add(B, "/g/Plain/P/q", "/g/Plain/P", EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckParity(Registry);
		TestEqual(TEXT("reparented A skips the public K"), Registry.BakedNonPublicAncestor[IndexOf(Registry, "/g/Ctor/K/A")], IndexOf(Registry, "/g/Ctor"));
	}

	// Mutation (cull): re-register omitting the whole /g/Ctor subtree, so those indices are freed and every remaining live index
	// must still match the raw walk.
	{
		FRegistryBuilder B(TEXT("NonPublicAncestorPkg"));
		Add(B, "/g", nullptr, EPathKind::Module);
		Add(B, "/g/Ref", "/g", EPathKind::Module);
		Add(B, "/g/Ref/fn", "/g/Ref", EPathKind::Function);
		Add(B, "/g/Deep", "/g", EPathKind::Module);
		Add(B, "/g/Deep/S", "/g/Deep", EPathKind::Class, EAccess::Scoped, EAccess::Internal,
			{ FStrongVersePath("/g/Ref") });
		Add(B, "/g/Deep/S/d", "/g/Deep/S", EPathKind::Data);
		Add(B, "/g/Plain", "/g", EPathKind::Module);
		Add(B, "/g/Plain/P", "/g/Plain", EPathKind::Class);
		Add(B, "/g/Plain/P/q", "/g/Plain/P", EPathKind::Data);
		Registry.RegisterPackagePaths(B);
		CheckParity(Registry);
		TestTrue(TEXT("/g/Ctor culled"), Registry.FindPath(FStrongVersePath("/g/Ctor")).IsNull());
	}

	// Mutation (unregister + re-register): free every slot then rebuild so the recycled FreeList indices are re-baked.
	{
		Registry.UnregisterPackagePaths(TEXT("NonPublicAncestorPkg"));
		FRegistryBuilder B(TEXT("NonPublicAncestorPkg2"));
		PopulateBase(B);
		Registry.RegisterPackagePaths(B);
		CheckParity(Registry);
	}

	TestTrue(TEXT("some live node's nearest non-public ancestor is above a public parent"), bAnySkipsPublicParent);
}

void FVersePathRegistryTestsBase::RunSharedPathAcrossBuildersTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Regression: a non-module path shared by several packages (a class under a shared module -- mirrors a builtin
	// like /verse.org/Verse/attribute that many packages reference) registered in ONE batch. Registration used to remove
	// and re-add the class, and the "already exists" branch for the later builders dropped the first builder's pending
	// fixup, leaving the transient {0,1} parent sentinel unresolved so the derived-data bake asserted in
	// GetModuleRawNoLock. Every builder in the batch describes the class, so it now keeps its handle and must still resolve
	// to its enclosing module.
	auto Populate = [](FRegistryBuilder& Builder)
	{
		Builder.RegisterPath({ .Path { FStrongVersePath("/verse.org") }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal });
		Builder.RegisterPath({ .Path { FStrongVersePath("/verse.org/Verse") }, .Parent { FStrongVersePath("/verse.org") }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal });
		Builder.RegisterPath({ .Path { FStrongVersePath("/verse.org/Verse/Shared") }, .Parent { FStrongVersePath("/verse.org/Verse") }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Internal });
		Builder.RegisterPath({ .Path { FStrongVersePath("/verse.org/Verse/Shared/member") }, .Parent { FStrongVersePath("/verse.org/Verse/Shared") }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Internal });
	};

	FVersePathRegistry Registry;

	FRegistryBuilder A(TEXT("PkgA"));
	FRegistryBuilder B(TEXT("PkgB"));
	FRegistryBuilder C(TEXT("PkgC"));
	Populate(A);
	Populate(B);
	Populate(C);

	// Seed so the shared paths already exist before the batch re-register.
	Registry.RegisterPackagePaths(A);
	Registry.RegisterPackagePaths(B);
	Registry.RegisterPackagePaths(C);
	const FPathHandle SeededSharedHandle = Registry.FindPath(FStrongVersePath("/verse.org/Verse/Shared"));

	// Re-register all three in one batch -- must not assert in the bake.
	TSet<FRegistryBuilder> Batch;
	Batch.Add(A);
	Batch.Add(B);
	Batch.Add(C);
	Registry.RegisterPackagePaths(Batch);

	const FPathHandle SharedHandle = Registry.FindPath(FStrongVersePath("/verse.org/Verse/Shared"));
	const FPathHandle ModuleHandle = Registry.FindPath(FStrongVersePath("/verse.org/Verse"));
	if (TestTrue(TEXT("shared class is registered after batch re-register"), !SharedHandle.IsNull())
		&& TestTrue(TEXT("shared module is registered after batch re-register"), !ModuleHandle.IsNull()))
	{
		TestTrue(TEXT("shared class keeps its handle across the batch re-register"), SharedHandle == SeededSharedHandle);
		TestEqual(TEXT("shared class resolves to its enclosing module (no dangling {0,1} parent)"),
			Registry.GetModuleNoLock(SharedHandle.Index), ModuleHandle.Index);
	}
}

// =====================================================================================================
// Batch append ordering and shared-module reference counting
// =====================================================================================================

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

// =====================================================================================================
// Serialized path index stability and load/resave
// =====================================================================================================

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

// =====================================================================================================
// Cook strip and editor-optional serialization
// =====================================================================================================

UE::VersePathRegistry::FRegistryBuilder FVersePathRegistryTestsBase::MakeFullFixture()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Full order: [0]=Module(sv) [1]=Class(sv) [2]=Data_A(stripped) [3]=Fn(sv) [4]=Data_B(stripped)
	FRegistryBuilder Full(TEXT("me@fortnite.com-PkgA"));
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com") }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/C") }, .Parent { FStrongVersePath("/me@fortnite.com") }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/C/A") }, .Parent { FStrongVersePath("/me@fortnite.com/C") }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public, .WriteAccess = EAccess::Public, .Flags = EFlags::Var });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/C/Fn") }, .Parent { FStrongVersePath("/me@fortnite.com/C") }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/C/B") }, .Parent { FStrongVersePath("/me@fortnite.com/C") }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Full.BuildSerializedPaths();
	return Full;
}

UE::VersePathRegistry::FRegistryBuilder FVersePathRegistryTestsBase::MakePreservedDataFixture()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Entity and Component mirror the prefab fields FVersePathInjection::PopulatePrefabRegistry registers: Data paths under the
	// prefab class, flagged Preserve, with the read access of the subobject's owning field.
	FRegistryBuilder Full(TEXT("me@fortnite.com-PkgA"));
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com") }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/P") }, .Parent { FStrongVersePath("/me@fortnite.com") }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/P/A") }, .Parent { FStrongVersePath("/me@fortnite.com/P") }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/P/Entity") }, .Parent { FStrongVersePath("/me@fortnite.com/P") }, .Kind = EPathKind::Data,
		.ReadAccess = EAccess::Scoped, .ReadScopeAccessPaths { FStrongVersePath("/me@fortnite.com") }, .Flags = EFlags::Preserve });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/P/Fn") }, .Parent { FStrongVersePath("/me@fortnite.com/P") }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/P/B") }, .Parent { FStrongVersePath("/me@fortnite.com/P") }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Full.RegisterPath({ .Path { FStrongVersePath("/me@fortnite.com/P/Component") }, .Parent { FStrongVersePath("/me@fortnite.com/P") }, .Kind = EPathKind::Data,
		.ReadAccess = EAccess::Internal, .Flags = EFlags::Preserve });
	Full.RegisterPath({ .Path { FStrongVersePath("/other@fortnite.com") }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Full.BuildSerializedPaths();
	return Full;
}

UE::VersePathRegistry::FRegistryBuilder FVersePathRegistryTestsBase::RoundTripBuilder(UE::VersePathRegistry::FRegistryBuilder& In, UE::VersePathRegistry::ESerializeStripMode StripMode)
{
	using namespace UE::VersePathRegistry;

	TArray<uint8> Buffer;
	FCustomVersionContainer WrittenVersions;
	{
		FMemoryWriter Writer(Buffer);
		In.Serialize(Writer, StripMode);
		WrittenVersions = Writer.GetCustomVersions();
	}

	FRegistryBuilder Out;
	FMemoryReader Reader(Buffer);
	Reader.SetCustomVersions(WrittenVersions);
	Reader << Out;
	return Out;
}

// A client/server cook strips Kind::Data paths from the serialized builder to save runtime memory, but the published blob
// indices (recorded in VM objects at cook time, identically for every target) must stay valid/be reconcilable even if that means we return InvalidVersePathHandle
// Specifically, surviving paths must keep their original index and be resolvable to the proper serialized verse path, while a stripped path's index resolves to an invalid handle.
void FVersePathRegistryTestsBase::RunSerializedPathStripDataTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ClassPath("/me@fortnite.com/Class");
	const FStrongVersePath DataPath("/me@fortnite.com/Class/Data");
	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	// Round-trips a builder through a memory archive using the given strip mode, carrying the custom versions the package
	// linker embeds. Loading always auto-detects the format from the stream, so the reader uses operator<<.
	const auto RoundTrip = [](FRegistryBuilder& In, ESerializeStripMode StripMode) -> FRegistryBuilder
	{
		TArray<uint8> Buffer;
		FCustomVersionContainer WrittenVersions;
		{
			FMemoryWriter Writer(Buffer);
			In.Serialize(Writer, StripMode);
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
	Saved.RegisterPath({ .Path { DataPath }, .Parent { ClassPath }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { FunctionPath }, .Parent { ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Saved.BuildSerializedPaths();

	const int32 ClassIndex = Saved.GetSerializedPathIndex(ClassPath);
	const int32 DataIndex = Saved.GetSerializedPathIndex(DataPath);
	const int32 FunctionIndex = Saved.GetSerializedPathIndex(FunctionPath);
	TestTrue(TEXT("Class path has a serialized blob index"), ClassIndex != INDEX_NONE);
	TestTrue(TEXT("Data path has a serialized blob index"), DataIndex != INDEX_NONE);
	TestTrue(TEXT("Function path has a serialized blob index"), FunctionIndex != INDEX_NONE);

	// The Data path is registered before the Function, so a compacting strip (one that renumbered) would shift the
	// Function's index down. The stripped format must preserve it instead.
	TestTrue(TEXT("Data path precedes the Function path in registration order"), DataIndex < FunctionIndex);

	// Full serialization keeps every path, including Data.
	{
		FRegistryBuilder Loaded = RoundTrip(Saved, ESerializeStripMode::None);
		TestEqual(TEXT("Full load keeps every path"), Loaded.Num(), Saved.Num());
		TestEqual(TEXT("Full: class index resolves"), Loaded.GetCommittedPath(ClassIndex), ClassPath.ToWeak());
		TestEqual(TEXT("Full: data index resolves"), Loaded.GetCommittedPath(DataIndex), DataPath.ToWeak());
		TestEqual(TEXT("Full: function index resolves"), Loaded.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());
	}

	// Stripped serialization drops Kind::Data paths but preserves the surviving indices.
	{
		FRegistryBuilder Loaded = RoundTrip(Saved, ESerializeStripMode::StripData);
		TestEqual(TEXT("Stripped load drops the single Data path"), Loaded.Num(), Saved.Num() - 1);

		// Survivors resolve at their ORIGINAL indices (no renumbering).
		TestEqual(TEXT("Stripped: class index still resolves to the class path"), Loaded.GetCommittedPath(ClassIndex), ClassPath.ToWeak());
		TestEqual(TEXT("Stripped: function index still resolves to the function path"), Loaded.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());

		// The stripped Data path's index resolves to an invalid handle rather than another survivor.
		TestFalse(TEXT("Stripped: data index resolves to an invalid handle"), Loaded.GetCommittedPath(DataIndex).IsValidHandle());
	}
}

// A reference-collecting pass (FArchiveHasReferences and friends) invokes Serialize with an archive that is neither saving
// nor loading. The builder holds no object references, so such a pass must leave its committed path tables intact -- otherwise
// a loaded payload's VM objects could no longer resolve the blob indices they recorded at cook time.
void FVersePathRegistryTestsBase::RunSerializedPathReferenceCollectorTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Stands in for FArchiveHasReferences-style archives: an object-reference collector that is neither saving nor loading.
	class FReferenceCollectorStandInArchive : public FArchive
	{
	public:
		FReferenceCollectorStandInArchive() { ArIsObjectReferenceCollector = true; }
		virtual FString GetArchiveName() const override { return TEXT("FReferenceCollectorStandInArchive"); }
	};

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ClassPath("/me@fortnite.com/Class");
	const FStrongVersePath FunctionPath("/me@fortnite.com/Class/Function");

	FRegistryBuilder Saved(TEXT("me@fortnite.com-PackageA"));
	Saved.RegisterPath({ .Path { Module }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { ClassPath }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
	Saved.RegisterPath({ .Path { FunctionPath }, .Parent { ClassPath }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
	Saved.BuildSerializedPaths();
	const int32 FunctionIndex = Saved.GetSerializedPathIndex(FunctionPath);
	TestTrue(TEXT("Function path has a serialized blob index"), FunctionIndex != INDEX_NONE);

	// Load a builder so it holds committed path tables, mirroring a cooked payload after load.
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
	TestEqual(TEXT("Committed path resolves after load"), Loaded.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());

	// A non-saving, non-loading reference scan must not disturb the loaded builder's committed tables.
	{
		FReferenceCollectorStandInArchive ReferenceCollector;
		ReferenceCollector << Loaded;
	}
	TestEqual(TEXT("Committed path still resolves after a reference-collecting pass"), Loaded.GetCommittedPath(FunctionIndex), FunctionPath.ToWeak());
	TestEqual(TEXT("Reference-collecting pass preserves the loaded path count"), Loaded.Num(), Saved.Num());
}

// GetStrippedIndexRank maps a full (pre-strip) index to its position in the editor-optional Data delta: INDEX_NONE for a
// survivor/dense/out-of-range index, and the clear-rank (count of clear bits before it) for a stripped Data index.
void FVersePathRegistryTestsBase::RunStrippedIndexRankTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	FRegistryBuilder Full = MakeFullFixture();
	FRegistryBuilder Stripped = RoundTripBuilder(Full, ESerializeStripMode::StripData);

	const auto Idx = [&Full](const TCHAR* Path) { return Full.GetSerializedPathIndex(FStrongVersePath(Path)); };

	// Survivors / dense / out-of-range have no rank in the delta.
	TestEqual(TEXT("Module survivor has no stripped rank"), Stripped.GetStrippedIndexRank(Idx(TEXT("/me@fortnite.com"))), (int32)INDEX_NONE);
	TestEqual(TEXT("Class survivor has no stripped rank"), Stripped.GetStrippedIndexRank(Idx(TEXT("/me@fortnite.com/C"))), (int32)INDEX_NONE);
	TestEqual(TEXT("Fn survivor has no stripped rank"), Stripped.GetStrippedIndexRank(Idx(TEXT("/me@fortnite.com/C/Fn"))), (int32)INDEX_NONE);
	TestEqual(TEXT("Out-of-range index has no stripped rank"), Stripped.GetStrippedIndexRank(9999), (int32)INDEX_NONE);

	// Stripped Data slots resolve to their clear-ranks, 0 and 1.
	TestEqual(TEXT("Data_A clear-rank"), Stripped.GetStrippedIndexRank(Idx(TEXT("/me@fortnite.com/C/A"))), 0);
	TestEqual(TEXT("Data_B clear-rank"), Stripped.GetStrippedIndexRank(Idx(TEXT("/me@fortnite.com/C/B"))), 1);
}

// Validates the exact math UVersePathRegistryPayload::GetCommittedPath performs, without UObjects. The delta stands in for
// UVersePathRegistryEditorOptionalData::StrippedDataPaths (the Data paths in clear-bit order).
void FVersePathRegistryTestsBase::RunEditorOptionalDeltaResolutionTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	FRegistryBuilder Full = MakeFullFixture();
	FRegistryBuilder Stripped = RoundTripBuilder(Full, ESerializeStripMode::StripData);

	TArray<FWeakVersePath> Delta; // == UVersePathRegistryEditorOptionalData::StrippedDataPaths
	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		if (Desc->Kind == EPathKind::Data)
		{
			Delta.Add(Desc->Path.ToWeak());
		}
	}

	// Client: the stripped payload alone.
	const auto ResolveClient = [&Stripped](int32 Index) { return Stripped.GetCommittedPath(Index); };
	// Editor: the delta covers a stripped index, otherwise fall back to the stripped payload (survivor/dense).
	const auto ResolveEditor = [&Stripped, &Delta](int32 Index)
	{
		const int32 ClearRank = Stripped.GetStrippedIndexRank(Index);
		return (ClearRank != INDEX_NONE) ? Delta[ClearRank] : Stripped.GetCommittedPath(Index);
	};

	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		const FWeakVersePath Expected = Desc->Path.ToWeak();
		const int32 Index = Full.GetSerializedPathIndex(Expected);
		TestEqual(TEXT("Editor resolves the full pre-strip path"), ResolveEditor(Index), Expected);
		if (Desc->Kind == EPathKind::Data)
		{
			TestFalse(TEXT("Client: a stripped Data index resolves to an invalid handle"), ResolveClient(Index).IsValidHandle());
		}
		else
		{
			TestEqual(TEXT("Client: a survivor index resolves"), ResolveClient(Index), Expected);
		}
	}
}

// Validates the single-builder co-registration (survivors + appended Data in one call) and documents the two-call wipe pitfall.
void FVersePathRegistryTestsBase::RunEditorOptionalRegistrationTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	FRegistryBuilder Full = MakeFullFixture();

	// The Data descriptors the sidecar would carry.
	TArray<FRegistryBuilder::FPathDesc> DataDescs;
	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		if (Desc->Kind == EPathKind::Data)
		{
			DataDescs.Add(*Desc);
		}
	}

	// Correct path: stripped survivors + appended Data, ONE registration.
	{
		FRegistryBuilder Stripped = RoundTripBuilder(Full, ESerializeStripMode::StripData);
		for (const FRegistryBuilder::FPathDesc& Desc : DataDescs)
		{
			Stripped.RegisterPath(Desc);
		}

		FVersePathRegistry Registry;
		Registry.RegisterPackagePaths(Stripped);

		FPathData Tmp;
		TestTrue(TEXT("Survivor class registered"), Registry.TryGetPathData(FStrongVersePath("/me@fortnite.com/C"), Tmp));
		TestTrue(TEXT("Data_A registered"), Registry.TryGetPathData(FStrongVersePath("/me@fortnite.com/C/A"), Tmp));
		TestFalse(TEXT("Data_A has a parent"), Tmp.Parent.IsNull());
		// A write to the var Data path from a same-scope function is allowed (parent chain + access intact).
		TestTrue(TEXT("CanWrite Data_A from the sibling function"),
			Registry.CanWrite(FStrongVersePath("/me@fortnite.com/C/Fn"), FStrongVersePath("/me@fortnite.com/C/A")));
	}

	// This is why the load path appends Data into the survivor builder and registers ONCE, rather than registering the Data
	// separately under the same package name: a registry package root must be a module (CollectPackageRoots asserts
	// ParentDesc.Kind == EPathKind::Module). A Data-only builder's roots are the Data paths (their class parent is absent),
	// so a second RegisterPackagePaths for the same package would not merely wipe the survivors -- it would assert. The
	// single-registration contract in UVersePathRegistryPayload::Serialize is therefore required, not just preferred.
}

// Only Data paths are strippable, and EFlags::Preserve opts one out whatever its other flags.
void FVersePathRegistryTestsBase::RunIsStrippableTests()
{
	using namespace UE::VersePathRegistry;

	const auto IsStrippable = [](const EPathKind Kind, const EFlags Flags)
	{
		return FRegistryBuilder::FPathDesc{ .Kind = Kind, .Flags = Flags }.IsStrippable();
	};

	TestTrue(TEXT("Data path is strippable"), IsStrippable(EPathKind::Data, EFlags::None));
	TestTrue(TEXT("Var Data path is strippable"), IsStrippable(EPathKind::Data, EFlags::Var));
	TestFalse(TEXT("Preserve Data path is not strippable"), IsStrippable(EPathKind::Data, EFlags::Preserve));
	TestFalse(TEXT("Preserve Var Data path is not strippable"), IsStrippable(EPathKind::Data, EFlags::Var | EFlags::Preserve));

	for (const EPathKind Kind : { EPathKind::Module, EPathKind::Interface, EPathKind::Class, EPathKind::Function, EPathKind::Alias })
	{
		TestFalse(TEXT("Non-Data path is not strippable"), IsStrippable(Kind, EFlags::None));
		TestFalse(TEXT("Non-Data path with Preserve is not strippable"), IsStrippable(Kind, EFlags::Preserve));
	}

	TestEqual(TEXT("Preserve has a name in registry dumps"), LexToString(EFlags::Preserve), TEXT("Preserve"));
}

// A cooked client or server must still resolve and access check prefab fields, so a stripped serialize keeps the Data paths
// flagged Preserve alongside the non-Data survivors and drops only the unflagged Data paths.
void FVersePathRegistryTestsBase::RunSerializedPathStripPreservedDataTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Module("/me@fortnite.com");
	const FStrongVersePath ForeignModule("/other@fortnite.com");
	const FStrongVersePath FunctionPath("/me@fortnite.com/P/Fn");
	const FStrongVersePath StrippedDataA("/me@fortnite.com/P/A");
	const FStrongVersePath StrippedDataB("/me@fortnite.com/P/B");
	const FStrongVersePath EntityField("/me@fortnite.com/P/Entity");
	const FStrongVersePath ComponentField("/me@fortnite.com/P/Component");

	FRegistryBuilder Full = MakePreservedDataFixture();

	{
		FRegistryBuilder Loaded = RoundTripBuilder(Full, ESerializeStripMode::None);
		TestEqual(TEXT("Full load keeps every path"), Loaded.Num(), Full.Num());
		TestTrue(TEXT("Full load keeps the Preserve flag"), Loaded.Contains(EntityField) && EnumHasAnyFlags(Loaded.FindChecked(EntityField).Flags, EFlags::Preserve));
	}

	FRegistryBuilder Stripped = RoundTripBuilder(Full, ESerializeStripMode::StripData);
	TestEqual(TEXT("Stripped load drops only the two unflagged Data paths"), Stripped.Num(), Full.Num() - 2);
	TestFalse(TEXT("Unflagged Data_A is stripped"), Stripped.Contains(StrippedDataA));
	TestFalse(TEXT("Unflagged Data_B is stripped"), Stripped.Contains(StrippedDataB));
	TestTrue(TEXT("Preserved component field survives the strip"), Stripped.Contains(ComponentField));
	if (TestTrue(TEXT("Preserved entity field survives the strip"), Stripped.Contains(EntityField)))
	{
		const FRegistryBuilder::FPathDesc& EntityDesc = Stripped.FindChecked(EntityField);
		TestTrue(TEXT("Preserved field keeps its Preserve flag"), EnumHasAnyFlags(EntityDesc.Flags, EFlags::Preserve));
		TestTrue(TEXT("Preserved field keeps its scoped read access"), EntityDesc.ReadAccess == EAccess::Scoped);
		if (TestEqual(TEXT("Preserved field keeps its read scope"), EntityDesc.ReadScopeAccessPaths.Num(), 1))
		{
			TestEqual(TEXT("Preserved field's read scope is its module"), EntityDesc.ReadScopeAccessPaths[0].ToWeak(), Module.ToWeak());
		}
	}

	// Published indices are not renumbered: each survivor, preserved Data included, resolves at its pre-strip index.
	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		const FWeakVersePath Expected = Desc->Path.ToWeak();
		const FWeakVersePath Resolved = Stripped.GetCommittedPath(Full.GetSerializedPathIndex(Expected));
		if (Desc->IsStrippable())
		{
			TestFalse(TEXT("Client: a stripped Data index resolves to an invalid handle"), Resolved.IsValidHandle());
		}
		else
		{
			TestEqual(TEXT("Client: a survivor index resolves to its own path"), Resolved, Expected);
		}
	}

	// A client registers the stripped payload alone.
	FVersePathRegistry Registry;
	Registry.RegisterPackagePaths(Stripped);

	FPathData EntityData;
	if (TestTrue(TEXT("Client registers the preserved entity field"), Registry.TryGetPathData(EntityField, EntityData)))
	{
		TestTrue(TEXT("Registered entity field reports IsPreserve"), EntityData.IsPreserve());
		TestFalse(TEXT("Registered entity field has its class parent"), EntityData.Parent.IsNull());
	}
	FPathData StrippedData;
	TestFalse(TEXT("Client does not register the stripped Data_A"), Registry.TryGetPathData(StrippedDataA, StrippedData));

	TestTrue(TEXT("Scoped entity field readable from inside its scope"), Registry.CanRead(FunctionPath, EntityField));
	TestFalse(TEXT("Scoped entity field unreadable from a foreign module"), Registry.CanRead(ForeignModule, EntityField));
	TestTrue(TEXT("Internal component field readable from its own module"), Registry.CanRead(FunctionPath, ComponentField));
	TestFalse(TEXT("Internal component field unreadable from a foreign module"), Registry.CanRead(ForeignModule, ComponentField));
}

// A cooked editor resolves a stripped index through the sidecar by its clear-rank, so the sidecar must hold exactly the paths
// the runtime payload dropped. A preserved Data path stays in the runtime payload, so it must neither take a rank nor appear in
// the sidecar, or every stripped path after it resolves to the wrong sidecar entry.
void FVersePathRegistryTestsBase::RunEditorOptionalPreservedDataTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath StrippedDataA("/me@fortnite.com/P/A");
	const FStrongVersePath StrippedDataB("/me@fortnite.com/P/B");
	const FStrongVersePath EntityField("/me@fortnite.com/P/Entity");
	const FStrongVersePath ComponentField("/me@fortnite.com/P/Component");

	FRegistryBuilder Full = MakePreservedDataFixture();
	FRegistryBuilder Stripped = RoundTripBuilder(Full, ESerializeStripMode::StripData);

	TestEqual(TEXT("Data_A clear-rank"), Stripped.GetStrippedIndexRank(Full.GetSerializedPathIndex(StrippedDataA)), 0);
	TestEqual(TEXT("Data_B clear-rank skips the preserved entity field before it"), Stripped.GetStrippedIndexRank(Full.GetSerializedPathIndex(StrippedDataB)), 1);
	TestEqual(TEXT("Preserved entity field has no stripped rank"), Stripped.GetStrippedIndexRank(Full.GetSerializedPathIndex(EntityField)), (int32)INDEX_NONE);
	TestEqual(TEXT("Preserved component field has no stripped rank"), Stripped.GetStrippedIndexRank(Full.GetSerializedPathIndex(ComponentField)), (int32)INDEX_NONE);

	// Mirrors UVersePathRegistryEditorOnlyData::InitFromBuilder, which snapshots the strippable descriptors in registration order.
	TArray<FRegistryBuilder::FPathDesc> SidecarDescs;
	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		if (Desc->IsStrippable())
		{
			SidecarDescs.Add(*Desc);
		}
	}
	if (TestEqual(TEXT("Sidecar holds only the unflagged Data paths"), SidecarDescs.Num(), 2))
	{
		TestEqual(TEXT("Sidecar rank 0 is Data_A"), SidecarDescs[0].Path.ToWeak(), StrippedDataA.ToWeak());
		TestEqual(TEXT("Sidecar rank 1 is Data_B"), SidecarDescs[1].Path.ToWeak(), StrippedDataB.ToWeak());
	}

	// Same lookup as UVersePathRegistryPayload::GetCommittedPath with a loaded sidecar.
	const auto ResolveEditor = [&Stripped, &SidecarDescs](const int32 Index) -> FWeakVersePath
	{
		const int32 ClearRank = Stripped.GetStrippedIndexRank(Index);
		if (ClearRank == INDEX_NONE)
		{
			return Stripped.GetCommittedPath(Index);
		}
		return SidecarDescs.IsValidIndex(ClearRank) ? SidecarDescs[ClearRank].Path.ToWeak() : InvalidVersePathHandle;
	};
	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		const FWeakVersePath Expected = Desc->Path.ToWeak();
		TestEqual(TEXT("Editor resolves every pre-strip index to its own path"), ResolveEditor(Full.GetSerializedPathIndex(Expected)), Expected);
	}

	// The cooked editor appends the sidecar to the stripped payload and registers once, which must give back the full path set.
	for (const FRegistryBuilder::FPathDesc& Desc : SidecarDescs)
	{
		Stripped.RegisterPath(Desc);
	}
	TestEqual(TEXT("Stripped payload plus sidecar holds every path once"), Stripped.Num(), Full.Num());

	FVersePathRegistry Registry;
	Registry.RegisterPackagePaths(Stripped);
	for (const FRegistryBuilder::FPathDesc* Desc : Full.GetPathDescsInRegistrationOrder())
	{
		FPathData PathData;
		TestTrue(TEXT("Cooked editor registers every pre-strip path"), Registry.TryGetPathData(Desc->Path, PathData));
	}
	FPathData EntityData;
	TestTrue(TEXT("Cooked editor keeps the Preserve flag on the entity field"), Registry.TryGetPathData(EntityField, EntityData) && EntityData.IsPreserve());
}

// =====================================================================================================
// Re-registration events and handle stability
// =====================================================================================================

void FVersePathRegistryTestsBase::RunQueuedUnregistersFlushTogetherTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Garbage collection destroys payloads in no particular order, so a package can be destroyed before one that refers to
	// it. Queued unregisters leave everything registered until the flush, which removes them together, so no remaining path
	// is ever left referencing a freed one.
	const FStrongVersePath ModuleA("/A");
	const FStrongVersePath Base("/A/Base");
	const FStrongVersePath ModuleB("/B");
	const FStrongVersePath Derived("/B/Derived");
	const FName PackageA(TEXT("A"));
	const FName PackageB(TEXT("B"));

	auto RegisterA = [&](FVersePathRegistry& Registry)
	{
		FRegistryBuilder Builder(PackageA);
		Builder.RegisterPath({ .Path { ModuleA }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Base }, .Parent { ModuleA }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	};
	auto RegisterB = [&](FVersePathRegistry& Registry)
	{
		FRegistryBuilder Builder(PackageB);
		Builder.RegisterPath({ .Path { ModuleB }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Derived }, .Parent { ModuleB }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ClassSuper { Base } });
		Registry.RegisterPackagePaths(Builder);
	};

	// The package that is referred to is queued first, as an unlucky destruction order would do.
	{
		FVersePathRegistry Registry;
		RegisterA(Registry);
		RegisterB(Registry);
		const FPathHandle H_Base = Registry.FindPath(Base);

		Registry.QueueUnregisterPackagePaths(PackageA);
		Registry.QueueUnregisterPackagePaths(PackageB);
		TestTrue(TEXT("A queued package stays registered until the flush"), Registry.FindPath(Base) == H_Base);
		FPathData DerivedData;
		if (TestTrue(TEXT("/B/Derived readable before the flush"), Registry.TryGetPathData(Derived, DerivedData)))
		{
			TestTrue(TEXT("The subclass still names its super before the flush"), DerivedData.ClassSuper == H_Base);
		}

		FRegistryEvents Events;
		Registry.FlushPendingUnregisters(&Events);
		TestEqual(TEXT("The flush removes both packages' paths"), Events.RemovedPaths.Num(), 4);
		TestEqual(TEXT("No path is left behind to report as updated"), Events.UpdatedPaths.Num(), 0);
		TestTrue(TEXT("/A/Base is removed"), Registry.FindPath(Base).IsNull());
		TestTrue(TEXT("/B/Derived is removed"), Registry.FindPath(Derived).IsNull());

		FRegistryEvents SecondFlushEvents;
		Registry.FlushPendingUnregisters(&SecondFlushEvents);
		TestEqual(TEXT("A second flush has nothing to do"), SecondFlushEvents.Num(), 0);
	}

	// A package registered again before the flush is reconciled in place, and its queued unregister is dropped.
	{
		FVersePathRegistry Registry;
		RegisterA(Registry);
		const FPathHandle H_Base = Registry.FindPath(Base);

		Registry.QueueUnregisterPackagePaths(PackageA);
		RegisterA(Registry);

		FRegistryEvents Events;
		Registry.FlushPendingUnregisters(&Events);
		TestEqual(TEXT("The re-registered package is not unregistered"), Events.Num(), 0);
		TestTrue(TEXT("/A/Base keeps its handle"), Registry.FindPath(Base) == H_Base);
	}

	// An immediate unregister also drops the queued one, and queueing an unknown package is harmless.
	{
		FVersePathRegistry Registry;
		RegisterA(Registry);

		Registry.QueueUnregisterPackagePaths(PackageA);
		Registry.QueueUnregisterPackagePaths(FName(TEXT("NeverRegistered")));
		Registry.UnregisterPackagePaths(PackageA);
		TestTrue(TEXT("The immediate unregister removes /A/Base"), Registry.FindPath(Base).IsNull());

		RegisterA(Registry);
		FRegistryEvents Events;
		Registry.FlushPendingUnregisters(&Events);
		TestEqual(TEXT("The flush does not remove the package registered after the immediate unregister"), Events.Num(), 0);
		TestFalse(TEXT("/A/Base is registered"), Registry.FindPath(Base).IsNull());
	}
}

void FVersePathRegistryTestsBase::RunBatchUnregisterTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A package is unregistered together with the packages that refer to it, so no remaining path is ever left referencing
	// a freed one, whatever order the caller lists them in.
	const FStrongVersePath ModuleA("/A");
	const FStrongVersePath Base("/A/Base");
	const FStrongVersePath ModuleB("/B");
	const FStrongVersePath Derived("/B/Derived");
	const FStrongVersePath ModuleC("/C");
	const FName PackageA(TEXT("A"));
	const FName PackageB(TEXT("B"));
	const FName PackageC(TEXT("C"));

	auto RegisterA = [&PackageA, &ModuleA, &Base](FVersePathRegistry& Registry)
	{
		FRegistryBuilder Builder(PackageA);
		Builder.RegisterPath({ .Path { ModuleA }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Base }, .Parent { ModuleA }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	};
	auto RegisterB = [&PackageB, &ModuleB, &Derived, &Base](FVersePathRegistry& Registry)
	{
		FRegistryBuilder Builder(PackageB);
		Builder.RegisterPath({ .Path { ModuleB }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Derived }, .Parent { ModuleB }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ClassSuper { Base } });
		Registry.RegisterPackagePaths(Builder);
	};
	auto RegisterC = [&PackageC, &ModuleC](FVersePathRegistry& Registry)
	{
		FRegistryBuilder Builder(PackageC);
		Builder.RegisterPath({ .Path { ModuleC }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	};

	for (const bool bReferencedPackageFirst : { true, false })
	{
		FVersePathRegistry Registry;
		RegisterA(Registry);
		RegisterB(Registry);
		RegisterC(Registry);
		const FPathHandle H_ModuleC = Registry.FindPath(ModuleC);

		const TArray<FName> PackageNames = bReferencedPackageFirst
			? TArray<FName>{ PackageA, FName(), FName(TEXT("NeverRegistered")), PackageB }
			: TArray<FName>{ PackageB, FName(), FName(TEXT("NeverRegistered")), PackageA };
		FRegistryEvents Events;
		Registry.UnregisterPackagePaths(PackageNames, &Events);
		TestEqual(TEXT("The batch removes both packages' paths"), Events.RemovedPaths.Num(), 4);
		TestEqual(TEXT("No path is left behind to report as updated"), Events.UpdatedPaths.Num(), 0);
		TestTrue(TEXT("/A/Base is removed"), Registry.FindPath(Base).IsNull());
		TestTrue(TEXT("/B/Derived is removed"), Registry.FindPath(Derived).IsNull());
		TestTrue(TEXT("A package outside the batch keeps its paths"), Registry.FindPath(ModuleC) == H_ModuleC);
		TestEqual(TEXT("Only the package outside the batch remains"), Registry.Num(), 1);
	}

	// The batch drops the queued unregisters of the packages it removes, so a later flush leaves their new registration alone.
	{
		FVersePathRegistry Registry;
		RegisterA(Registry);
		RegisterB(Registry);

		Registry.QueueUnregisterPackagePaths(PackageA);
		Registry.UnregisterPackagePaths(TArray<FName>{ PackageA, PackageB });
		RegisterA(Registry);

		FRegistryEvents Events;
		Registry.FlushPendingUnregisters(&Events);
		TestEqual(TEXT("The flush does not remove the package registered after the batch"), Events.Num(), 0);
		TestFalse(TEXT("/A/Base is registered"), Registry.FindPath(Base).IsNull());
	}

	// A batch with nothing registered in it changes nothing.
	{
		FVersePathRegistry Registry;
		RegisterA(Registry);

		FRegistryEvents Events;
		Registry.UnregisterPackagePaths(TArray<FName>{}, &Events);
		Registry.UnregisterPackagePaths(TArray<FName>{ FName(), FName(TEXT("NeverRegistered")) }, &Events);
		TestEqual(TEXT("A batch of unknown packages is a no-op"), Events.Num(), 0);
		TestFalse(TEXT("/A/Base is still registered"), Registry.FindPath(Base).IsNull());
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

		const FPathHandle H_C = Registry.FindPath(C);
		const FPathHandle H_Member = Registry.FindPath(CMember);

		// Re-registration Pkg but C is now a module with a child underneath it.
		FRegistryEvents Events;
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { C }, .Parent { Root }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public }));
			TestTrue(TEXT("Expect path registration to succeed"), Builder.RegisterPath(
				{ .Path { CChild }, .Parent { C }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public }));
			Registry.RegisterPackagePaths(Builder, &Events);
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

		// A kind change is reconciled in place, so the handle survives and consumers see an update rather than a remove and
		// re-add.
		TestTrue(TEXT("C keeps its handle across the class->module kind change"), Registry.FindPath(C) == H_C);
		TestTrue(TEXT("C (kind changed) is reported as an updated path"), Events.UpdatedPaths.Contains(H_C));
		TestFalse(TEXT("C is not reported as removed on a kind change"), Events.RemovedPaths.Contains(H_C));
		TestTrue(TEXT("CMember is reported removed"), Events.RemovedPaths.Contains(H_Member));
		TestFalse(TEXT("CMember's handle no longer valid"), Registry.IsValidHandle(H_Member));
		if (TestEqual(TEXT("Exactly one added path (CChild)"), Events.AddedPaths.Num(), 1))
		{
			TestTrue(TEXT("Added path is CChild"), Events.AddedPaths[0] == Registry.FindPath(CChild));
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

		const FPathHandle H_X = Registry.FindPath(X);

		// Re-register Pkg with X now as a function with no children
		FRegistryEvents EventsToFunction;
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { X }, .Parent { Root }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder, &EventsToFunction);
		}

		FPathData XData;
		if (TestTrue(TEXT("X still registered after module->function"), Registry.TryGetPathData(X, XData)))
		{
			TestEqual(TEXT("X is now a function"), XData.Kind, EPathKind::Function);
		}
		TestTrue(TEXT("Old child Y removed (does not apply to a function)"), Registry.FindPath(Y).IsNull());
		TestTrue(TEXT("Old grandchild D removed"), Registry.FindPath(YData).IsNull());
		TestTrue(TEXT("X keeps its handle across module->function"), Registry.FindPath(X) == H_X);
		TestTrue(TEXT("X (kind changed) reported as updated"), EventsToFunction.UpdatedPaths.Contains(H_X));
		TestFalse(TEXT("X not reported as added on kind change"), EventsToFunction.AddedPaths.Contains(H_X));
		TestFalse(TEXT("X not reported as removed on kind change"), EventsToFunction.RemovedPaths.Contains(H_X));

		// Re-register Pkg with X back as a module again with a different child
		FRegistryEvents EventsToModule;
		{
			FRegistryBuilder Builder(TEXT("Pkg"));
			Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { X }, .Parent { Root }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { Z }, .Parent { X }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder, &EventsToModule);
		}
		if (TestTrue(TEXT("X registered after function->module"), Registry.TryGetPathData(X, XData)))
		{
			TestEqual(TEXT("X is a module again"), XData.Kind, EPathKind::Module);
		}
		TestTrue(TEXT("X keeps its handle across function->module"), Registry.FindPath(X) == H_X);
		TestTrue(TEXT("X (kind changed back) reported as updated"), EventsToModule.UpdatedPaths.Contains(H_X));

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

void FVersePathRegistryTestsBase::RunHandleStabilityTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Org("/org");
	const FStrongVersePath C("/org/C");
	const FStrongVersePath D1("/org/C/d1");
	const FStrongVersePath D2("/org/C/d2");

	FVersePathRegistry Registry;
	RegisterOrgClassData1(Registry, Org, C, D1);

	const FPathHandle H_org = Registry.FindPath(Org);
	const FPathHandle H_C = Registry.FindPath(C);
	const FPathHandle H_d1 = Registry.FindPath(D1);
	TestFalse(TEXT("/org registered"), H_org.IsNull());
	TestFalse(TEXT("/org/C registered"), H_C.IsNull());
	TestFalse(TEXT("/org/C/d1 registered"), H_d1.IsNull());

	// Adding a sibling must leave the existing paths untouched, with the same handles and no update events.
	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Org }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { Org }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { D1 }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { D2 }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestTrue(TEXT("/org handle stable"), Registry.FindPath(Org) == H_org);
	TestTrue(TEXT("/org/C handle stable"), Registry.FindPath(C) == H_C);
	TestTrue(TEXT("/org/C/d1 handle stable"), Registry.FindPath(D1) == H_d1);

	const FPathHandle H_d2 = Registry.FindPath(D2);
	TestFalse(TEXT("/org/C/d2 registered"), H_d2.IsNull());

	if (TestEqual(TEXT("Exactly one added path"), Events.AddedPaths.Num(), 1))
	{
		TestTrue(TEXT("Added path is /org/C/d2"), Events.AddedPaths[0] == H_d2);
	}
	TestEqual(TEXT("No updated paths on pure add"), Events.UpdatedPaths.Num(), 0);
	TestEqual(TEXT("No removed paths on pure add"), Events.RemovedPaths.Num(), 0);
}

void FVersePathRegistryTestsBase::RunUpdatedPathsAccuracyTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Org("/org");
	const FStrongVersePath C("/org/C");
	const FStrongVersePath D1("/org/C/d1");

	FVersePathRegistry Registry;
	RegisterOrgClassData1(Registry, Org, C, D1);

	const FPathHandle H_org = Registry.FindPath(Org);
	const FPathHandle H_C = Registry.FindPath(C);
	const FPathHandle H_d1 = Registry.FindPath(D1);

	// (a) A flag-only change on /org/C must report just /org/C, not its parent or children.
	{
		FRegistryEvents Events;
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Org }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { Org }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Flags = EFlags::Abstract });
		Builder.RegisterPath({ .Path { D1 }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);

		TestTrue(TEXT("/org/C handle stable after flag change"), Registry.FindPath(C) == H_C);
		if (TestEqual(TEXT("Exactly one updated path (flag change)"), Events.UpdatedPaths.Num(), 1))
		{
			TestTrue(TEXT("Updated path is /org/C"), Events.UpdatedPaths[0] == H_C);
		}
		TestFalse(TEXT("/org not listed as updated"), Events.UpdatedPaths.Contains(H_org));
		TestEqual(TEXT("No added paths on flag change"), Events.AddedPaths.Num(), 0);
		TestEqual(TEXT("No removed paths on flag change"), Events.RemovedPaths.Num(), 0);

		FPathData CData;
		if (TestTrue(TEXT("/org/C still registered"), Registry.TryGetPathData(C, CData)))
		{
			TestTrue(TEXT("/org/C is now Abstract"), CData.IsAbstract());
		}
	}

	// (b) An access-only change on /org/C/d1 must report just /org/C/d1.
	{
		FRegistryEvents Events;
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Org }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { Org }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .Flags = EFlags::Abstract });
		Builder.RegisterPath({ .Path { D1 }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Private });
		Registry.RegisterPackagePaths(Builder, &Events);

		TestTrue(TEXT("/org/C/d1 handle stable after access change"), Registry.FindPath(D1) == H_d1);
		if (TestEqual(TEXT("Exactly one updated path (access change)"), Events.UpdatedPaths.Num(), 1))
		{
			TestTrue(TEXT("Updated path is /org/C/d1"), Events.UpdatedPaths[0] == H_d1);
		}
		TestFalse(TEXT("/org/C not listed as updated"), Events.UpdatedPaths.Contains(H_C));
		TestEqual(TEXT("No added paths on access change"), Events.AddedPaths.Num(), 0);
		TestEqual(TEXT("No removed paths on access change"), Events.RemovedPaths.Num(), 0);
	}
}

void FVersePathRegistryTestsBase::RunNoOpReRegisterKeepsIntervalLabelsTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// An identical re-registration must not invalidate the interval labels, which would force an O(registry) rebuild on
	// the next access query.
	const FStrongVersePath Org("/org");
	const FStrongVersePath C("/org/C");
	const FStrongVersePath D1("/org/C/d1");

	FVersePathRegistry Registry;
	RegisterOrgClassData1(Registry, Org, C, D1);

	// An access query lazily builds the interval labels.
	(void)Registry.CanRead(C, D1);
	TestTrue(TEXT("interval labels valid after an access query"), Registry.bIntervalLabelsValid);

	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Org }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { Org }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { D1 }, .Parent { C }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestEqual(TEXT("no paths added on identical re-register"), Events.AddedPaths.Num(), 0);
	TestEqual(TEXT("no paths updated on identical re-register"), Events.UpdatedPaths.Num(), 0);
	TestEqual(TEXT("no paths removed on identical re-register"), Events.RemovedPaths.Num(), 0);
	TestTrue(TEXT("interval labels remain valid after a no-op re-register"), Registry.bIntervalLabelsValid);
}

void FVersePathRegistryTestsBase::RunMultiBuilderConflictingDescriptorTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Two builders in one batch describe the same shared module with conflicting data. The reconcile keeps the last
	// builder's fields, and the reference fixup must resolve from that same descriptor so a path never mixes one builder's
	// access level with another's scope list.
	const FStrongVersePath M("/M");
	const FStrongVersePath N("/N");

	FVersePathRegistry Registry;

	FRegistryBuilder PBuilder(TEXT("P"));
	PBuilder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	FRegistryBuilder QBuilder(TEXT("Q"));
	QBuilder.RegisterPath({ .Path { N }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	QBuilder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Scoped,
		.ReadScopeAccessPaths = { N } });

	TArray<FRegistryBuilder*> Ordered = { &PBuilder, &QBuilder };
	Registry.AppendBuilders(Ordered, nullptr);

	const FPathHandle H_N = Registry.FindPath(N);
	TestFalse(TEXT("/N registered"), H_N.IsNull());

	FPathData MData;
	if (TestTrue(TEXT("/M data readable"), Registry.TryGetPathData(M, MData)))
	{
		TestTrue(TEXT("/M read access is Scoped (last-writer)"), MData.ReadAccess == EAccess::Scoped);
		if (TestEqual(TEXT("/M scopes exactly one path (references match the winning descriptor)"), MData.ReadScopeAccessPaths.Num(), 1))
		{
			TestTrue(TEXT("/M's scope names /N"), MData.ReadScopeAccessPaths[0].Path == N);
		}
	}
}

void FVersePathRegistryTestsBase::RunDuplicateScopeListDetectedTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// The order-independent reference-list compare must consume each descriptor entry once, or an existing [A, A] list
	// compares equal to a new [A, B] list and the B grant is never installed.
	const FStrongVersePath Root("/root");
	const FStrongVersePath A("/A");
	const FStrongVersePath B("/B");
	const FStrongVersePath M("/root/M");

	FVersePathRegistry Registry;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { A }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { B }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { M }, .Parent { Root }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { A, A } });
		Registry.RegisterPackagePaths(Builder);
	}
	const FPathHandle H_B = Registry.FindPath(B);
	const FPathHandle H_M = Registry.FindPath(M);
	TestFalse(TEXT("/B registered"), H_B.IsNull());
	TestFalse(TEXT("/root/M registered"), H_M.IsNull());

	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { A }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { B }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { M }, .Parent { Root }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { A, B } });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestTrue(TEXT("/root/M reported updated when its duplicated scope list gained a distinct entry"), Events.UpdatedPaths.Contains(H_M));
	FPathData MData;
	if (TestTrue(TEXT("/root/M readable"), Registry.TryGetPathData(M, MData)))
	{
		TestTrue(TEXT("/root/M's scope now includes /B (the B grant was installed)"), MData.ReadScopeAccessPaths.ContainsByPredicate(
			[&B](const FScopeAccessPath& Scope) { return Scope.Path == B; }));
	}
}

void FVersePathRegistryTestsBase::RunAliasReRegisterNotSpuriousUpdateTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// An Alias's TypeAliasTarget must be resolved into the shared field, or every identical re-registration is flagged as
	// changed (spurious update events and interval-label invalidation).
	const FStrongVersePath Root("/root");
	const FStrongVersePath Target("/T");
	const FStrongVersePath Al("/root/Al");

	FVersePathRegistry Registry;

	auto RegisterWith = [&](FRegistryEvents* Events)
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Target }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Al }, .Parent { Root }, .Kind = EPathKind::Alias, .ReadAccess = EAccess::Public,
			.TypeAliasTarget = Target });
		Registry.RegisterPackagePaths(Builder, Events);
	};

	RegisterWith(nullptr);
	const FPathHandle H_T = Registry.FindPath(Target);
	const FPathHandle H_Al = Registry.FindPath(Al);
	TestFalse(TEXT("/root/Al registered"), H_Al.IsNull());

	// ClassSuper and TypeAliasTarget share storage.
	FPathData AlData;
	if (TestTrue(TEXT("/root/Al readable"), Registry.TryGetPathData(Al, AlData)))
	{
		TestTrue(TEXT("alias target resolved into the shared field"), AlData.ClassSuper == H_T);
	}

	FRegistryEvents Events;
	RegisterWith(&Events);
	TestFalse(TEXT("identical alias re-registration does not spuriously report the alias updated"), Events.UpdatedPaths.Contains(H_Al));
	TestEqual(TEXT("identical alias re-registration reports no updates at all"), Events.UpdatedPaths.Num(), 0);
}

void FVersePathRegistryTestsBase::RunUnresolvedReferenceReRegisterNotSpuriousUpdateTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// The fixup nulls an unresolvable Parent or ClassSuper and drops unresolvable Interfaces, and keeps scope entries by path.
	// An identical re-registration must compare against that stored form, or every re-register reports the path updated and
	// invalidates the interval labels.
	const FStrongVersePath X("/X");
	const FStrongVersePath C("/X/C");
	const FStrongVersePath S("/X/S");
	const FStrongVersePath ExtParent("/external/unregistered");
	const FStrongVersePath ExtSuper("/external/Base");
	const FStrongVersePath ExtIface("/external/Iface");
	const FStrongVersePath ExtScope("/external/scope");

	FVersePathRegistry Registry;

	auto RegisterWith = [&](FRegistryEvents* Events)
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { X }, .Parent { ExtParent }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { X }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ClassSuper { ExtSuper }, .Interfaces = { ExtIface } });
		// Only /X in this mixed scope list resolves.
		Builder.RegisterPath({ .Path { S }, .Parent { X }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { X, ExtScope } });
		Registry.RegisterPackagePaths(Builder, Events);
	};

	FExpectedRegistryWarnings Warnings;
	RegisterWith(nullptr);
	Warnings.TestCaptured(TEXT("first registration warns about each unregistered reference"), {
		TEXT("'/X' has Parent path '/external/unregistered'"),
		TEXT("'/X/C' has ClassSuper path '/external/Base'"),
		TEXT("'/X/C' has Interface path '/external/Iface'") });
	const FPathHandle H_X = Registry.FindPath(X);

	{
		FPathData XData, CData, SData;
		if (TestTrue(TEXT("/X readable"), Registry.TryGetPathData(X, XData)))
		{
			TestTrue(TEXT("/X's unregistered parent was nulled"), XData.Parent.IsNull());
		}
		if (TestTrue(TEXT("/X/C readable"), Registry.TryGetPathData(C, CData)))
		{
			TestTrue(TEXT("/X/C's unregistered super was nulled"), CData.ClassSuper.IsNull());
			TestEqual(TEXT("/X/C's unregistered interface was dropped"), CData.Interfaces.Num(), 0);
		}
		if (TestTrue(TEXT("/X/S readable"), Registry.TryGetPathData(S, SData)))
		{
			if (TestEqual(TEXT("/X/S keeps both scope entries by path"), SData.ReadScopeAccessPaths.Num(), 2))
			{
				TestTrue(TEXT("/X/S's first scope entry is /X"), SData.ReadScopeAccessPaths[0].Path == X);
				TestTrue(TEXT("/X/S's second scope entry is the unregistered /external/scope"), SData.ReadScopeAccessPaths[1].Path == ExtScope);
			}
		}
	}

	(void)Registry.CanRead(S, C);
	TestTrue(TEXT("interval labels valid after an access query"), Registry.bIntervalLabelsValid);

	FRegistryEvents Events;
	RegisterWith(&Events);
	Warnings.TestCaptured(TEXT("identical re-register leaves the unchanged paths alone, so it repeats no warnings"), {});
	TestEqual(TEXT("no paths added on identical re-register with unresolved references"), Events.AddedPaths.Num(), 0);
	TestEqual(TEXT("no paths updated on identical re-register with unresolved references"), Events.UpdatedPaths.Num(), 0);
	TestEqual(TEXT("no paths removed on identical re-register with unresolved references"), Events.RemovedPaths.Num(), 0);
	TestTrue(TEXT("interval labels remain valid after the no-op re-register"), Registry.bIntervalLabelsValid);
	TestFalse(TEXT("/X with an unregistered parent is still not a registry root"), Registry.Roots.Contains(H_X.Index));
}

void FVersePathRegistryTestsBase::RunUnresolvedReferenceResolvedByLaterBuilderInBatchTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A reference that is unregistered when its path is reconciled but registered by a later builder in the same batch must
	// still count as changed so the fixup resolves it. Matching only against the current registry would leave it null. A scope
	// grant is stored by path, so /X/S is unchanged and its grant applies as soon as /E is registered.
	const FStrongVersePath X("/X");
	const FStrongVersePath C("/X/C");
	const FStrongVersePath S("/X/S");
	const FStrongVersePath E("/E");
	const FStrongVersePath EBase("/E/Base");

	FVersePathRegistry Registry;

	auto MakeP = [&](FRegistryBuilder& Builder)
	{
		Builder.RegisterPath({ .Path { X }, .Parent { E }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { X }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ClassSuper { EBase } });
		Builder.RegisterPath({ .Path { S }, .Parent { X }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { E } });
	};

	FExpectedRegistryWarnings Warnings;
	{
		FRegistryBuilder PBuilder(TEXT("P"));
		MakeP(PBuilder);
		Registry.RegisterPackagePaths(PBuilder);
	}
	Warnings.TestCaptured(TEXT("P registered alone warns about each path Q registers later"), {
		TEXT("'/X' has Parent path '/E'"),
		TEXT("'/X/C' has ClassSuper path '/E/Base'") });
	const FPathHandle H_X = Registry.FindPath(X);
	const FPathHandle H_C = Registry.FindPath(C);
	const FPathHandle H_S = Registry.FindPath(S);
	TestFalse(TEXT("/X with an unregistered parent is not a registry root"), Registry.Roots.Contains(H_X.Index));

	// P must be reconciled before Q registers the paths it references.
	FRegistryBuilder PBuilder(TEXT("P"));
	MakeP(PBuilder);
	FRegistryBuilder QBuilder(TEXT("Q"));
	QBuilder.RegisterPath({ .Path { E }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	QBuilder.RegisterPath({ .Path { EBase }, .Parent { E }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });

	FRegistryEvents Events;
	TArray<FRegistryBuilder*> Ordered = { &PBuilder, &QBuilder };
	Registry.AppendBuilders(Ordered, &Events);
	Warnings.TestCaptured(TEXT("the batch resolves every reference, so it warns about none"), {});

	const FPathHandle H_E = Registry.FindPath(E);
	const FPathHandle H_EBase = Registry.FindPath(EBase);
	TestFalse(TEXT("/E registered"), H_E.IsNull());
	TestFalse(TEXT("/E/Base registered"), H_EBase.IsNull());

	FPathData XData, CData, SData;
	if (TestTrue(TEXT("/X readable"), Registry.TryGetPathData(X, XData)))
	{
		TestTrue(TEXT("/X's parent resolved to /E registered later in the batch"), XData.Parent == H_E);
	}
	if (TestTrue(TEXT("/X/C readable"), Registry.TryGetPathData(C, CData)))
	{
		TestTrue(TEXT("/X/C's super resolved to /E/Base registered later in the batch"), CData.ClassSuper == H_EBase);
	}
	if (TestTrue(TEXT("/X/S readable"), Registry.TryGetPathData(S, SData)))
	{
		if (TestEqual(TEXT("/X/S keeps its scope entry"), SData.ReadScopeAccessPaths.Num(), 1))
		{
			TestTrue(TEXT("/X/S's scope entry is /E"), SData.ReadScopeAccessPaths[0].Path == E);
		}
	}
	TestTrue(TEXT("/X reported updated"), Events.UpdatedPaths.Contains(H_X));
	TestTrue(TEXT("/X/C reported updated"), Events.UpdatedPaths.Contains(H_C));
	TestFalse(TEXT("/X/S not reported updated, since its scope grant is stored by path"), Events.UpdatedPaths.Contains(H_S));
	TestTrue(TEXT("/E reads /X/S through the grant registered before /E"), Registry.CanRead(E, S));
	TestFalse(TEXT("/X no longer a registry root"), Registry.Roots.Contains(H_X.Index));

	Registry.RebuildIntervalLabelsNoLock();
	TestTrue(TEXT("/X/C is-a /E/Base after the batch"), Registry.IsClassNoLock(H_C.Index, H_EBase.Index));
}

// =====================================================================================================
// Culling, references, and slot reuse
// =====================================================================================================

void FVersePathRegistryTestsBase::RunCulledChildTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	const FStrongVersePath Org("/org");
	const FStrongVersePath C("/org/C");
	const FStrongVersePath D1("/org/C/d1");

	FVersePathRegistry Registry;
	RegisterOrgClassData1(Registry, Org, C, D1);

	const FPathHandle H_C = Registry.FindPath(C);
	const FPathHandle H_d1 = Registry.FindPath(D1);
	TestFalse(TEXT("/org/C registered"), H_C.IsNull());
	TestFalse(TEXT("/org/C/d1 registered"), H_d1.IsNull());

	// Dropping a child must not report its unchanged parent as updated.
	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Org }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { Org }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestTrue(TEXT("/org/C/d1 reported removed"), Events.RemovedPaths.Contains(H_d1));
	TestFalse(TEXT("/org/C/d1 handle no longer valid"), Registry.IsValidHandle(H_d1));
	TestTrue(TEXT("/org/C/d1 no longer findable"), Registry.FindPath(D1).IsNull());

	TestTrue(TEXT("/org/C handle stable"), Registry.FindPath(C) == H_C);
	TestFalse(TEXT("/org/C not listed as updated"), Events.UpdatedPaths.Contains(H_C));
	TestEqual(TEXT("No added paths on cull"), Events.AddedPaths.Num(), 0);
}

void FVersePathRegistryTestsBase::RunStaleReferenceAfterCullTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A surviving path whose scope grant names a culled module keeps the grant by path. Once the culled slot is reused in the
	// same Append, the grant's cached handle is stale and must not grant the slot's new occupant. NewMod is outside /M2, so it
	// can read B only through the grant.
	const FStrongVersePath M1("/M1");
	const FStrongVersePath M2("/M2");
	const FStrongVersePath B("/M2/B");
	const FStrongVersePath NewMod("/NewMod");

	FVersePathRegistry Registry;
	FExpectedRegistryWarnings Warnings;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M1 }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { M2 }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { B }, .Parent { M2 }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { M1 } });
		Registry.RegisterPackagePaths(Builder);
	}
	Warnings.TestCaptured(TEXT("initial registration resolves every reference"), {});

	const FPathHandle H_M1 = Registry.FindPath(M1);
	const FPathHandle H_B = Registry.FindPath(B);
	TestFalse(TEXT("/M1 registered"), H_M1.IsNull());
	TestFalse(TEXT("/M2/B registered"), H_B.IsNull());
	{
		FPathData BData;
		if (TestTrue(TEXT("/M2/B data readable"), Registry.TryGetPathData(B, BData)))
		{
			if (TestEqual(TEXT("B initially scopes exactly one path"), BData.ReadScopeAccessPaths.Num(), 1))
			{
				TestTrue(TEXT("B's scope names /M1"), BData.ReadScopeAccessPaths[0].Path == M1);
			}
		}
	}
	TestTrue(TEXT("/M1 reads B through the grant"), Registry.CanRead(M1, B));

	// /M1 is culled while B still scopes it, and NewMod, the only new path, reuses /M1's freed slot.
	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M2 }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { B }, .Parent { M2 }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { M1 } });
		Builder.RegisterPath({ .Path { NewMod }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}
	Warnings.TestCaptured(TEXT("a grant to an unregistered module is not a warning"), {});

	TestTrue(TEXT("/M1 culled"), Registry.FindPath(M1).IsNull());
	const FPathHandle H_NewMod = Registry.FindPath(NewMod);
	if (TestFalse(TEXT("/NewMod registered"), H_NewMod.IsNull()))
	{
		TestEqual(TEXT("NewMod reused /M1's freed slot (repro precondition)"), H_NewMod.Index, H_M1.Index);
	}

	TestTrue(TEXT("/M2/B handle stable"), Registry.FindPath(B) == H_B);
	TestFalse(TEXT("/M2/B not reported updated, since its descriptor and stored grant are unchanged"), Events.UpdatedPaths.Contains(H_B));

	FPathData BData;
	if (TestTrue(TEXT("/M2/B data readable after cull"), Registry.TryGetPathData(B, BData)))
	{
		if (TestEqual(TEXT("B keeps its grant to the culled /M1"), BData.ReadScopeAccessPaths.Num(), 1))
		{
			TestTrue(TEXT("B's grant still names /M1"), BData.ReadScopeAccessPaths[0].Path == M1);
		}
	}
	TestFalse(TEXT("NewMod, in /M1's old slot, does not read B through B's grant to /M1"), Registry.CanRead(NewMod, B));
}

void FVersePathRegistryTestsBase::RunCulledSuperClearedOnReconciledSubclassTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A recompile that drops a class's super and deletes the super class in the same package (as VerseTestScriptCmd does when
	// it compiles the next test script into the same package) culls the super while the subclass is reconciled. The stale super
	// handle must not compare equal to the descriptor's absent super, or the subclass keeps a handle to the freed path.
	const FStrongVersePath M("/M");
	const FStrongVersePath Base("/M/base");
	const FStrongVersePath ClassA("/M/classA");

	FVersePathRegistry Registry;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Base }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { ClassA }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ClassSuper { Base } });
		Registry.RegisterPackagePaths(Builder);
	}

	const FPathHandle H_Base = Registry.FindPath(Base);
	const FPathHandle H_ClassA = Registry.FindPath(ClassA);
	TestFalse(TEXT("/M/base registered"), H_Base.IsNull());
	TestFalse(TEXT("/M/classA registered"), H_ClassA.IsNull());
	{
		FPathData ClassAData;
		if (TestTrue(TEXT("/M/classA data readable"), Registry.TryGetPathData(ClassA, ClassAData)))
		{
			TestTrue(TEXT("classA's super is initially /M/base"), ClassAData.ClassSuper == H_Base);
		}
	}

	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { ClassA }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestTrue(TEXT("/M/base culled"), Registry.FindPath(Base).IsNull());
	TestTrue(TEXT("/M/classA handle stable"), Registry.FindPath(ClassA) == H_ClassA);
	TestTrue(TEXT("/M/classA reported updated (its super changed)"), Events.UpdatedPaths.Contains(H_ClassA));

	FPathData ClassAData;
	if (TestTrue(TEXT("/M/classA data readable after the cull"), Registry.TryGetPathData(ClassA, ClassAData)))
	{
		TestTrue(TEXT("classA no longer refers to the culled /M/base"), ClassAData.ClassSuper.IsNull());
	}
}

void FVersePathRegistryTestsBase::RunStaleReferenceReportTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Unregistering a package that another package still refers to leaves a stale reference, which compiler output never does.
	// It is reported only while VersePathRegistry.ReportStaleReferences is set.
	IConsoleVariable* ReportStaleReferences = IConsoleManager::Get().FindConsoleVariable(TEXT("VersePathRegistry.ReportStaleReferences"));
	if (!ReportStaleReferences)
	{
		// Written this way to avoid warning C6011: Dereferencing NULL pointer
		TestTrue(TEXT("VersePathRegistry.ReportStaleReferences is registered"), false);
		return;
	}
	// Set at its current priority, which is always accepted and leaves the CVar with the priority it had once restored.
	const bool bWasReporting = ReportStaleReferences->GetBool();
	const EConsoleVariableFlags ReportPriority = static_cast<EConsoleVariableFlags>(ReportStaleReferences->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT
	{
		ReportStaleReferences->Set(bWasReporting, ReportPriority);
	};

	const FStrongVersePath M1("/M1");
	const FStrongVersePath IFace("/M1/IFace");
	const FStrongVersePath M2("/M2");
	const FStrongVersePath B("/M2/B");

	auto UnregisterReferencedPackage = [&M1, &IFace, &M2, &B]()
	{
		FVersePathRegistry Registry;
		{
			FRegistryBuilder Builder(TEXT("P"));
			Builder.RegisterPath({ .Path { M1 }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { IFace }, .Parent { M1 }, .Kind = EPathKind::Interface, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder);
		}
		{
			FRegistryBuilder Builder(TEXT("Q"));
			Builder.RegisterPath({ .Path { M2 }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { B }, .Parent { M2 }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
				.Interfaces = { IFace } });
			Registry.RegisterPackagePaths(Builder);
		}
		Registry.UnregisterPackagePaths(TEXT("P"));
	};

	FExpectedRegistryWarnings Warnings;
	ReportStaleReferences->Set(false, ReportPriority);
	UnregisterReferencedPackage();
	Warnings.TestCaptured(TEXT("with the report off, removing /M1 logs nothing"), {});

	ReportStaleReferences->Set(true, ReportPriority);
	UnregisterReferencedPackage();
	Warnings.TestCaptured(TEXT("with the report on, removing /M1 names B's interface reference into it"), {
		TEXT("'/M2/B' has Interface path '/M1/IFace' that was removed") });

	TestTrue(TEXT("setting the report keeps the CVar's priority"),
		static_cast<EConsoleVariableFlags>(ReportStaleReferences->GetFlags() & ECVF_SetByMask) == ReportPriority);
}

void FVersePathRegistryTestsBase::RunFreedSlotDropsScopeGrantsTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A freed slot keeps its FPathData until it is reused, so it must drop the strong paths its scope grants hold.
	const FStrongVersePath Module("/M");
	const FStrongVersePath Class("/M/C");
	const FStrongVersePath Field("/M/C/Field");

	FVersePathRegistry Registry;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Module }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Class }, .Parent { Module }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ConstructorAccess = EAccess::Scoped, .ConstructorScopeAccessPaths = { FStrongVersePath("/Granted/Constructor") } });
		Builder.RegisterPath({ .Path { Field }, .Parent { Class }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Scoped,
			.WriteAccess = EAccess::Scoped, .ReadScopeAccessPaths = { FStrongVersePath("/Granted/Read") },
			.WriteScopeAccessPaths = { FStrongVersePath("/Granted/Write") }, .Flags = EFlags::Var });
		Registry.RegisterPackagePaths(Builder);
	}

	const FPathHandle H_Class = Registry.FindPath(Class);
	const FPathHandle H_Field = Registry.FindPath(Field);
	if (!TestFalse(TEXT("/M/C registered"), H_Class.IsNull()) || !TestFalse(TEXT("/M/C/Field registered"), H_Field.IsNull()))
	{
		return;
	}
	TestEqual(TEXT("/M/C has its constructor grant"), Registry.PathDatas[H_Class.Index].ConstructorScopeAccessPaths.Num(), 1);
	TestEqual(TEXT("/M/C/Field has its read grant"), Registry.PathDatas[H_Field.Index].ReadScopeAccessPaths.Num(), 1);
	TestEqual(TEXT("/M/C/Field has its write grant"), Registry.PathDatas[H_Field.Index].WriteScopeAccessPaths.Num(), 1);

	Registry.UnregisterPackagePaths(TEXT("P"));
	TestFalse(TEXT("/M/C's handle is freed"), Registry.IsValidHandle(H_Class));
	TestFalse(TEXT("/M/C/Field's handle is freed"), Registry.IsValidHandle(H_Field));
	TestTrue(TEXT("/M/C's freed slot drops its constructor grant"), Registry.PathDatas[H_Class.Index].ConstructorScopeAccessPaths.IsEmpty());
	TestTrue(TEXT("/M/C/Field's freed slot drops its read grant"), Registry.PathDatas[H_Field.Index].ReadScopeAccessPaths.IsEmpty());
	TestTrue(TEXT("/M/C/Field's freed slot drops its write grant"), Registry.PathDatas[H_Field.Index].WriteScopeAccessPaths.IsEmpty());
}

void FVersePathRegistryTestsBase::RunScopeGrantFollowsModulePathTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// The shape FVersePathInjection::PopulatePrefabRegistry registers: a prefab entity in the Assets package, scoped to a
	// module in the Code package through an editor-authored scope. That scope is not a compiler dependency, so Code can be
	// rebuilt, unregistered or registered later while Assets stays registered. The grant must follow the module's path:
	// never reach a module that reuses the removed module's slot, and apply again once the module is back.
	const FStrongVersePath Code("/C");
	const FStrongVersePath Secret("/C/Secret");
	const FStrongVersePath Other("/C/Other");
	const FStrongVersePath Assets("/A");
	const FStrongVersePath Prefab("/A/Prefab");
	const FStrongVersePath Entity("/A/Prefab/Entity");

	auto RegisterCode = [&Code](FVersePathRegistry& Registry, TConstArrayView<FStrongVersePath> Modules)
	{
		FRegistryBuilder Builder(TEXT("Code"));
		Builder.RegisterPath({ .Path { Code }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		for (const FStrongVersePath& Module : Modules)
		{
			Builder.RegisterPath({ .Path { Module }, .Parent { Code }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		}
		Registry.RegisterPackagePaths(Builder);
	};
	auto RegisterAssets = [&Assets, &Prefab, &Entity, &Secret](FVersePathRegistry& Registry)
	{
		FRegistryBuilder Builder(TEXT("Assets"));
		Builder.RegisterPath({ .Path { Assets }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Prefab }, .Parent { Assets }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Entity }, .Parent { Prefab }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { Secret } });
		Registry.RegisterPackagePaths(Builder);
	};

	FExpectedRegistryWarnings Warnings;
	{
		FVersePathRegistry Registry;
		RegisterCode(Registry, { Secret });
		RegisterAssets(Registry);
		const FPathHandle H_Secret = Registry.FindPath(Secret);
		TestTrue(TEXT("/C/Secret reads the entity through its grant"), Registry.CanRead(Secret, Entity));
		TestFalse(TEXT("/C is outside the grant"), Registry.CanRead(Code, Entity));

		// Code is rebuilt without /C/Secret and with a new /C/Other. Assets is not rebuilt.
		RegisterCode(Registry, { Other });
		const FPathHandle H_Other = Registry.FindPath(Other);
		TestEqual(TEXT("/C/Other reused /C/Secret's freed slot (repro precondition)"), H_Other.Index, H_Secret.Index);
		TestFalse(TEXT("/C/Other, in /C/Secret's old slot, does not read the entity"), Registry.CanRead(Other, Entity));

		FPathData EntityData;
		if (TestTrue(TEXT("entity readable"), Registry.TryGetPathData(Entity, EntityData))
			&& TestEqual(TEXT("the entity keeps its grant while /C/Secret is gone"), EntityData.ReadScopeAccessPaths.Num(), 1))
		{
			TestTrue(TEXT("the entity's grant still names /C/Secret"), EntityData.ReadScopeAccessPaths[0].Path == Secret);
		}

		// Code is rebuilt with /C/Secret again.
		RegisterCode(Registry, { Other, Secret });
		TestTrue(TEXT("re-added /C/Secret reads the entity again"), Registry.CanRead(Secret, Entity));
		TestFalse(TEXT("/C/Other still does not read the entity"), Registry.CanRead(Other, Entity));

		// Code is unregistered and registered again.
		Registry.UnregisterPackagePaths(TEXT("Code"));
		TestTrue(TEXT("/C/Secret gone with Code"), Registry.FindPath(Secret).IsNull());
		RegisterCode(Registry, { Secret });
		TestTrue(TEXT("/C/Secret reads the entity after Code is registered again"), Registry.CanRead(Secret, Entity));
	}
	{
		// Assets registers before Code.
		FVersePathRegistry Registry;
		RegisterAssets(Registry);
		RegisterCode(Registry, { Secret });
		TestTrue(TEXT("/C/Secret registered after the grant reads the entity"), Registry.CanRead(Secret, Entity));
	}
	Warnings.TestCaptured(TEXT("a grant to an unregistered module is not a warning"), {});
}

void FVersePathRegistryTestsBase::RunReusedSlotReferenceAliasTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A path is re-registered to grant a module that reused a culled slot. The ordered batch allocates /New before /Keep/C is
	// reconciled, so the old grant's handle resolves by raw index to /New. Scope grants compare by path, so the change from
	// /Old to /New is still seen and the grant follows /New.
	const FStrongVersePath Keep("/Keep");
	const FStrongVersePath C("/Keep/C");
	const FStrongVersePath Old("/Old");
	const FStrongVersePath New("/New");

	FVersePathRegistry Registry;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Keep }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { Keep }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { Old } });
		Builder.RegisterPath({ .Path { Old }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}

	const FPathHandle H_Old = Registry.FindPath(Old);
	const FPathHandle H_C = Registry.FindPath(C);
	TestFalse(TEXT("/Old registered"), H_Old.IsNull());
	TestFalse(TEXT("/Keep/C registered"), H_C.IsNull());

	FRegistryBuilder NewBuilder(TEXT("Q"));
	NewBuilder.RegisterPath({ .Path { New }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	FRegistryBuilder KeepBuilder(TEXT("P"));
	KeepBuilder.RegisterPath({ .Path { Keep }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	KeepBuilder.RegisterPath({ .Path { C }, .Parent { Keep }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
		.ReadScopeAccessPaths = { New } });

	FRegistryEvents Events;
	TArray<FRegistryBuilder*> Ordered = { &NewBuilder, &KeepBuilder };
	Registry.AppendBuilders(Ordered, &Events);

	TestTrue(TEXT("/Old culled"), Registry.FindPath(Old).IsNull());
	const FPathHandle H_New = Registry.FindPath(New);
	if (TestFalse(TEXT("/New registered"), H_New.IsNull()))
	{
		TestEqual(TEXT("/New reused /Old's freed slot (repro precondition)"), H_New.Index, H_Old.Index);
	}
	TestTrue(TEXT("/Keep/C handle stable"), Registry.FindPath(C) == H_C);
	TestTrue(TEXT("/Keep/C reported updated (its reference list changed)"), Events.UpdatedPaths.Contains(H_C));

	FPathData CData;
	if (TestTrue(TEXT("/Keep/C data readable"), Registry.TryGetPathData(C, CData)))
	{
		if (TestEqual(TEXT("/Keep/C scopes exactly one path"), CData.ReadScopeAccessPaths.Num(), 1))
		{
			TestTrue(TEXT("/Keep/C's scope names /New"), CData.ReadScopeAccessPaths[0].Path == New);
		}
	}
	TestTrue(TEXT("/New reads /Keep/C through the grant"), Registry.CanRead(New, C));
}

void FVersePathRegistryTestsBase::RunStaleChildIndexAfterModuleCullTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Removing a module nested under a surviving non-module must detach the freed slot from the parent's child set.
	// Otherwise the stale index lingers in ParentToChildren, and once another package reuses the slot, a later cull of the
	// parent removes the unrelated path.
	const FStrongVersePath K("/K");
	const FStrongVersePath C("/K/C");
	const FStrongVersePath M("/K/C/M");
	const FStrongVersePath Q("/Q");
	const FStrongVersePath Z("/Q/Z");

	FVersePathRegistry Registry;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { K }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { K }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { M }, .Parent { C }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	{
		FRegistryBuilder Builder(TEXT("Q"));
		Builder.RegisterPath({ .Path { Q }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}

	const FPathHandle H_M = Registry.FindPath(M);
	TestFalse(TEXT("/K/C/M registered"), H_M.IsNull());

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { K }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { K }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	TestTrue(TEXT("/K/C/M culled"), Registry.FindPath(M).IsNull());

	// /Q already exists, so /Q/Z is the only new allocation and takes /K/C/M's freed slot.
	{
		FRegistryBuilder Builder(TEXT("Q"));
		Builder.RegisterPath({ .Path { Q }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Z }, .Parent { Q }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	const FPathHandle H_Z = Registry.FindPath(Z);
	if (TestFalse(TEXT("/Q/Z registered"), H_Z.IsNull()))
	{
		TestEqual(TEXT("/Q/Z reused /K/C/M's freed slot (repro precondition)"), H_Z.Index, H_M.Index);
	}

	// Culling /K/C walks its child set, which must not contain the slot that /Q/Z took over.
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { K }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}

	TestTrue(TEXT("/K/C culled"), Registry.FindPath(C).IsNull());
	TestFalse(TEXT("/Q/Z (unrelated package) must survive P's cull of /K/C"), Registry.FindPath(Z).IsNull());
	TestTrue(TEXT("/Q/Z handle stable across the unrelated cull"), Registry.FindPath(Z) == H_Z);
}

void FVersePathRegistryTestsBase::RunCulledModuleRedefinedAsNonModuleKeptTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Recursively culling an absent module must not free a descendant that is still in the new builder (here reparented
	// under a surviving ancestor and redefined as a non-module). Freeing and reallocating it would break its stable handle
	// and report it in RemovedPaths.
	const FStrongVersePath M("/M");
	const FStrongVersePath A("/M/A");
	const FStrongVersePath B("/M/A/B");

	FVersePathRegistry Registry;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { A }, .Parent { M }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { B }, .Parent { A }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	const FPathHandle H_B = Registry.FindPath(B);
	TestFalse(TEXT("/M/A/B registered"), H_B.IsNull());

	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { B }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestTrue(TEXT("/M/A culled"), Registry.FindPath(A).IsNull());
	TestTrue(TEXT("/M/A/B handle stable across the ancestor cull + kind change"), Registry.FindPath(B) == H_B);
	TestFalse(TEXT("/M/A/B not reported removed"), Events.RemovedPaths.Contains(H_B));
	FPathData BData;
	if (TestTrue(TEXT("/M/A/B readable"), Registry.TryGetPathData(B, BData)))
	{
		TestTrue(TEXT("/M/A/B is now a Class"), BData.Kind == EPathKind::Class);
		TestTrue(TEXT("/M/A/B reparented under /M"), BData.Parent == Registry.FindPath(M));
	}
}

void FVersePathRegistryTestsBase::RunCulledSharedModuleUnderNonModuleTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Culling a non-module subtree must route a module child through reference-counted removal. Removing it as a
	// non-module asserts and bypasses ModuleToReferencingPackages.
	const FStrongVersePath Top("/Top");
	const FStrongVersePath Cls("/Top/Cls");
	const FStrongVersePath Mod("/Top/Cls/Mod"); // module parented under a class (unusual but accepted by the registry)

	FVersePathRegistry Registry;
	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { Top }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Cls }, .Parent { Top }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Mod }, .Parent { Cls }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	TestFalse(TEXT("/Top/Cls/Mod registered"), Registry.FindPath(Mod).IsNull());

	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { Top }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	TestTrue(TEXT("/Top/Cls culled"), Registry.FindPath(Cls).IsNull());
	TestTrue(TEXT("/Top/Cls/Mod culled cleanly (last referencer dropped)"), Registry.FindPath(Mod).IsNull());
	TestFalse(TEXT("/Top survives"), Registry.FindPath(Top).IsNull());

	// Re-registering the module shows no stale reference-count entry was left behind.
	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { Top }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Mod }, .Parent { Top }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	TestFalse(TEXT("/Top/Cls/Mod re-registers after clean cull"), Registry.FindPath(Mod).IsNull());
}

void FVersePathRegistryTestsBase::RunEmptyReRegisterClearsPackageRootsTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// An empty re-registration must clear the package's root set. Otherwise freed indices linger in PackageToRoots, and a
	// later package that reuses one of those slots is culled when this package is unregistered or re-registered.
	const FStrongVersePath PMod("/PMod");
	const FStrongVersePath PClass("/PMod/PClass");

	FVersePathRegistry Registry;
	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { PMod }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { PClass }, .Parent { PMod }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	TestTrue(TEXT("P has roots after initial registration"),
		Registry.PackageToRoots.Contains(FName(TEXT("P"))) && Registry.PackageToRoots[FName(TEXT("P"))].Num() > 0);

	{
		FRegistryBuilder Empty(TEXT("P"));
		Registry.RegisterPackagePaths(Empty);
	}
	const TSet<uint32>* PRoots = Registry.PackageToRoots.Find(FName(TEXT("P")));
	TestTrue(TEXT("P has no stale roots after empty re-registration"), PRoots == nullptr || PRoots->Num() == 0);
}

// =====================================================================================================
// Reparent, move between packages, and registry roots
// =====================================================================================================

void FVersePathRegistryTestsBase::RunMoveBetweenPackagesKeepsHandlesTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A compile that moves paths between packages registers both packages in one batch. The moved paths keep their handles
	// and nothing is reported, in either builder order. Ownership moves too, so only the new owner's unregister removes them.
	const FStrongVersePath SharedModule("/m");
	const FStrongVersePath MovedClass("/m/C");
	const FStrongVersePath MovedMember("/m/C/x");
	const FStrongVersePath KeptClass("/m/D");
	const FStrongVersePath MovedModule("/n");
	const FStrongVersePath MovedModuleClass("/n/E");
	const FName OldOwner(TEXT("P"));
	const FName NewOwner(TEXT("Q"));

	for (const bool bNewOwnerFirst : { false, true })
	{
		FVersePathRegistry Registry;
		{
			FRegistryBuilder Builder(OldOwner);
			Builder.RegisterPath({ .Path { SharedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { MovedClass }, .Parent { SharedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { MovedMember }, .Parent { MovedClass }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { KeptClass }, .Parent { SharedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { MovedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
			Builder.RegisterPath({ .Path { MovedModuleClass }, .Parent { MovedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
			Registry.RegisterPackagePaths(Builder);
		}
		const FPathHandle H_SharedModule = Registry.FindPath(SharedModule);
		const FPathHandle H_MovedClass = Registry.FindPath(MovedClass);
		const FPathHandle H_MovedMember = Registry.FindPath(MovedMember);
		const FPathHandle H_KeptClass = Registry.FindPath(KeptClass);
		const FPathHandle H_MovedModule = Registry.FindPath(MovedModule);
		const FPathHandle H_MovedModuleClass = Registry.FindPath(MovedModuleClass);

		// P keeps /m/D. Q takes /m/C with its member, and all of /n.
		FRegistryBuilder OldOwnerBuilder(OldOwner);
		OldOwnerBuilder.RegisterPath({ .Path { SharedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		OldOwnerBuilder.RegisterPath({ .Path { KeptClass }, .Parent { SharedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		FRegistryBuilder NewOwnerBuilder(NewOwner);
		NewOwnerBuilder.RegisterPath({ .Path { SharedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		NewOwnerBuilder.RegisterPath({ .Path { MovedClass }, .Parent { SharedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		NewOwnerBuilder.RegisterPath({ .Path { MovedMember }, .Parent { MovedClass }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		NewOwnerBuilder.RegisterPath({ .Path { MovedModule }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		NewOwnerBuilder.RegisterPath({ .Path { MovedModuleClass }, .Parent { MovedModule }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });

		TArray<FRegistryBuilder*> Batch = { &OldOwnerBuilder, &NewOwnerBuilder };
		if (bNewOwnerFirst)
		{
			Swap(Batch[0], Batch[1]);
		}
		FRegistryEvents Events;
		Registry.AppendBuilders(Batch, &Events);

		TestEqual(TEXT("A move reports no removed paths"), Events.RemovedPaths.Num(), 0);
		TestEqual(TEXT("A move reports no added paths"), Events.AddedPaths.Num(), 0);
		TestEqual(TEXT("A move reports no updated paths"), Events.UpdatedPaths.Num(), 0);
		TestTrue(TEXT("The shared module keeps its handle"), Registry.FindPath(SharedModule) == H_SharedModule);
		TestTrue(TEXT("The moved class keeps its handle"), Registry.FindPath(MovedClass) == H_MovedClass);
		TestTrue(TEXT("The moved member keeps its handle"), Registry.FindPath(MovedMember) == H_MovedMember);
		TestTrue(TEXT("The class left behind keeps its handle"), Registry.FindPath(KeptClass) == H_KeptClass);
		TestTrue(TEXT("The moved module keeps its handle"), Registry.FindPath(MovedModule) == H_MovedModule);
		TestTrue(TEXT("The moved module's class keeps its handle"), Registry.FindPath(MovedModuleClass) == H_MovedModuleClass);

		const TSet<uint32>* SharedModuleChildren = Registry.ParentToChildren.Find(H_SharedModule.Index);
		TestTrue(TEXT("The shared module keeps both classes as children"), SharedModuleChildren != nullptr
			&& SharedModuleChildren->Contains(H_MovedClass.Index) && SharedModuleChildren->Contains(H_KeptClass.Index));
		const TSet<uint32>* MovedClassChildren = Registry.ParentToChildren.Find(H_MovedClass.Index);
		TestTrue(TEXT("The moved class keeps its member as a child"), MovedClassChildren != nullptr
			&& MovedClassChildren->Contains(H_MovedMember.Index));

		const TSet<FName>* SharedModuleReferences = Registry.GetModuleToReferencingPackages().Find(SharedModule.ToWeak());
		TestTrue(TEXT("Both packages reference the shared module"), SharedModuleReferences != nullptr
			&& SharedModuleReferences->Num() == 2 && SharedModuleReferences->Contains(OldOwner) && SharedModuleReferences->Contains(NewOwner));
		const TSet<FName>* MovedModuleReferences = Registry.GetModuleToReferencingPackages().Find(MovedModule.ToWeak());
		TestTrue(TEXT("Only the new owner references the moved module"), MovedModuleReferences != nullptr
			&& MovedModuleReferences->Num() == 1 && MovedModuleReferences->Contains(NewOwner));

		FRegistryEvents OldOwnerUnregisterEvents;
		Registry.UnregisterPackagePaths(OldOwner, &OldOwnerUnregisterEvents);
		TestEqual(TEXT("Unregistering the old owner removes only the class it kept"), OldOwnerUnregisterEvents.RemovedPaths.Num(), 1);
		TestTrue(TEXT("The class left behind is removed with its owner"), Registry.FindPath(KeptClass).IsNull());
		TestTrue(TEXT("The shared module stays for the new owner"), Registry.FindPath(SharedModule) == H_SharedModule);
		TestTrue(TEXT("The moved class stays for the new owner"), Registry.FindPath(MovedClass) == H_MovedClass);
		TestTrue(TEXT("The moved member stays for the new owner"), Registry.FindPath(MovedMember) == H_MovedMember);
		TestTrue(TEXT("The moved module stays for the new owner"), Registry.FindPath(MovedModule) == H_MovedModule);
		TestTrue(TEXT("The moved module's class stays for the new owner"), Registry.FindPath(MovedModuleClass) == H_MovedModuleClass);

		Registry.UnregisterPackagePaths(NewOwner);
		TestTrue(TEXT("The shared module is removed with its last owner"), Registry.FindPath(SharedModule).IsNull());
		TestTrue(TEXT("The moved class is removed with the new owner"), Registry.FindPath(MovedClass).IsNull());
		TestTrue(TEXT("The moved member is removed with the new owner"), Registry.FindPath(MovedMember).IsNull());
		TestTrue(TEXT("The moved module is removed with the new owner"), Registry.FindPath(MovedModule).IsNull());
		TestTrue(TEXT("The moved module's class is removed with the new owner"), Registry.FindPath(MovedModuleClass).IsNull());
	}
}

void FVersePathRegistryTestsBase::RunMoveBetweenPackagesKeepsReferencesTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A third package's references to moved paths still name them after the move. A moved path whose own data also changed is
	// the only path reported, as updated under its stable handle.
	const FStrongVersePath M("/M");
	const FStrongVersePath Super("/M/S");
	const FStrongVersePath R("/R");
	const FStrongVersePath RC("/R/C");

	FVersePathRegistry Registry;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Super }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	{
		FRegistryBuilder Builder(TEXT("R"));
		Builder.RegisterPath({ .Path { R }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { RC }, .Parent { R }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Scoped,
			.ReadScopeAccessPaths = { M }, .ClassSuper { Super } });
		Registry.RegisterPackagePaths(Builder);
	}
	const FPathHandle H_M = Registry.FindPath(M);
	const FPathHandle H_Super = Registry.FindPath(Super);
	const FPathHandle H_RC = Registry.FindPath(RC);

	// P is now empty, and Q declares the same paths with /M's read access narrowed.
	FRegistryBuilder OldOwnerBuilder(TEXT("P"));
	FRegistryBuilder NewOwnerBuilder(TEXT("Q"));
	NewOwnerBuilder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Internal });
	NewOwnerBuilder.RegisterPath({ .Path { Super }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });

	FRegistryEvents Events;
	TArray<FRegistryBuilder*> Batch = { &OldOwnerBuilder, &NewOwnerBuilder };
	Registry.AppendBuilders(Batch, &Events);

	TestEqual(TEXT("A move reports no removed paths"), Events.RemovedPaths.Num(), 0);
	TestEqual(TEXT("A move reports no added paths"), Events.AddedPaths.Num(), 0);
	if (TestEqual(TEXT("Only the changed path is reported"), Events.UpdatedPaths.Num(), 1))
	{
		TestTrue(TEXT("The changed path is reported under its stable handle"), Events.UpdatedPaths[0] == H_M);
	}
	TestTrue(TEXT("/M keeps its handle"), Registry.FindPath(M) == H_M);
	TestTrue(TEXT("/M/S keeps its handle"), Registry.FindPath(Super) == H_Super);

	FPathData MData;
	if (TestTrue(TEXT("/M data readable"), Registry.TryGetPathData(M, MData)))
	{
		TestTrue(TEXT("/M takes the new owner's read access"), MData.ReadAccess == EAccess::Internal);
	}

	FPathData RCData;
	if (TestTrue(TEXT("/R/C data readable"), Registry.TryGetPathData(RC, RCData)))
	{
		TestTrue(TEXT("/R/C keeps its handle"), Registry.FindPath(RC) == H_RC);
		if (TestEqual(TEXT("/R/C still scopes exactly one path"), RCData.ReadScopeAccessPaths.Num(), 1))
		{
			TestTrue(TEXT("/R/C's scope still names /M"), RCData.ReadScopeAccessPaths[0].Path == M);
		}
		TestTrue(TEXT("/R/C's super still names /M/S"), RCData.ClassSuper == H_Super);
	}
}

void FVersePathRegistryTestsBase::RunSameBatchReparentDetachesOldEdgeTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A path added under one parent and reparented by a later builder in the same batch must leave no stale child edge
	// under its original parent, or a later cull of that parent follows the stale index onto whatever reused the slot.
	const FStrongVersePath A("/A");
	const FStrongVersePath B("/B");
	const FStrongVersePath X("/A/X");

	FVersePathRegistry Registry;

	FRegistryBuilder B1(TEXT("pkgA"));
	B1.RegisterPath({ .Path { A }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	B1.RegisterPath({ .Path { B }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	B1.RegisterPath({ .Path { X }, .Parent { A }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	FRegistryBuilder B2(TEXT("pkgB"));
	B2.RegisterPath({ .Path { X }, .Parent { B }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	TArray<FRegistryBuilder*> Ordered = { &B1, &B2 };
	Registry.AppendBuilders(Ordered, nullptr);

	const FPathHandle H_A = Registry.FindPath(A);
	const FPathHandle H_B = Registry.FindPath(B);
	const FPathHandle H_X = Registry.FindPath(X);
	if (TestFalse(TEXT("/A/X registered"), H_X.IsNull()))
	{
		FPathData XData;
		if (TestTrue(TEXT("/A/X readable"), Registry.TryGetPathData(X, XData)))
		{
			TestTrue(TEXT("/A/X parent is /B after the same-batch reparent"), XData.Parent == H_B);
		}
		const TSet<uint32>* AChildren = Registry.ParentToChildren.Find(H_A.Index);
		TestFalse(TEXT("/A no longer lists /A/X as a child (no stale edge)"), AChildren != nullptr && AChildren->Contains(H_X.Index));
		const TSet<uint32>* BChildren = Registry.ParentToChildren.Find(H_B.Index);
		if (TestTrue(TEXT("/B has a child set"), BChildren != nullptr))
		{
			// The check is to suppress MSVC's broken 6011 warning which can't see that TestTrue guarantees a valid pointer
			check(BChildren);
			TestTrue(TEXT("/B lists /A/X as a child"), BChildren->Contains(H_X.Index));
		}
	}
}

void FVersePathRegistryTestsBase::RunSentinelParentReRootedInBatchTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// In a multi-builder batch, one builder adds a new path under a parent (its Parent holds the transient {0,1} sentinel
	// until the deferred fixup) while a later builder describes the same path as a root. The match must detect the
	// difference and set the parent to Null, or RebuildIntervalLabelsNoLock asserts on a live path with a non-null invalid
	// parent.
	const FStrongVersePath P("/P");
	const FStrongVersePath X("/X");

	FVersePathRegistry Registry;

	FRegistryBuilder B1(TEXT("pkgA"));
	B1.RegisterPath({ .Path { P }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
	B1.RegisterPath({ .Path { X }, .Parent { P }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	FRegistryBuilder B2(TEXT("pkgB"));
	B2.RegisterPath({ .Path { X }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });

	TArray<FRegistryBuilder*> Ordered = { &B1, &B2 };
	Registry.AppendBuilders(Ordered, nullptr);

	const FPathHandle H_X = Registry.FindPath(X);
	if (TestFalse(TEXT("/X registered"), H_X.IsNull()))
	{
		FPathData XData;
		if (TestTrue(TEXT("/X readable"), Registry.TryGetPathData(X, XData)))
		{
			TestTrue(TEXT("/X settled as a root (no leftover {0,1} sentinel parent)"), XData.Parent.IsNull());
		}
	}
	// An access query forces the interval-label rebuild.
	(void)Registry.CanRead(X, X);
	TestTrue(TEXT("interval labels built without a sentinel-parent assert"), Registry.bIntervalLabelsValid);
}

void FVersePathRegistryTestsBase::RunReparentedRootNotDuplicatedInRootsTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Reparenting an existing registry root under a parent registered by another package (absent from the root's own
	// builder) must remove it from Roots. The bake does not rebuild Roots, so a stale entry would make Dump enumerate the
	// path twice.
	FVersePathRegistry Registry;

	// Enough live paths that updating one takes the incremental (not full) bake path.
	const FStrongVersePath Big("/big");
	{
		FRegistryBuilder Builder(TEXT("Big"));
		Builder.RegisterPath({ .Path { Big }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		for (int32 i = 0; i < 12; ++i)
		{
			const FStrongVersePath Mi(*FString::Printf(TEXT("/big/m%d"), i));
			Builder.RegisterPath({ .Path { Mi }, .Parent { Big }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		}
		Registry.RegisterPackagePaths(Builder);
	}
	const FStrongVersePath A("/big/m0");

	const FStrongVersePath X("/X");
	{
		FRegistryBuilder Builder(TEXT("XPkg"));
		Builder.RegisterPath({ .Path { X }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	const FPathHandle H_X = Registry.FindPath(X);
	const FPathHandle H_A = Registry.FindPath(A);
	TestTrue(TEXT("X is initially a registry root"), Registry.Roots.Contains(H_X.Index));

	{
		FRegistryBuilder Builder(TEXT("XPkg"));
		Builder.RegisterPath({ .Path { X }, .Parent { A }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}

	{
		FPathData XData;
		if (TestTrue(TEXT("X readable"), Registry.TryGetPathData(X, XData)))
		{
			TestTrue(TEXT("X's parent is now A"), XData.Parent == H_A);
		}
	}
	TestFalse(TEXT("reparented X must NOT remain in Roots (no duplicate Dump enumeration)"), Registry.Roots.Contains(H_X.Index));
}

// =====================================================================================================
// Class super and kind-change edges
// =====================================================================================================

void FVersePathRegistryTestsBase::RunCrossPackageSuperKindChangeTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// A class's ClassSuper can stay a valid handle while another package's reconcile changes that super to a non-class
	// kind, since the subclass is not revisited. The class-interval rebuild and the raw class walk must not assert on a live
	// non-class super. The subclass simply stops being a subclass.
	const FStrongVersePath Mod("/pkg");
	const FStrongVersePath Base("/pkg/Base");
	const FStrongVersePath Derived("/pkg/Derived");

	FVersePathRegistry Registry;
	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { Mod }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Base }, .Parent { Mod }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	{
		FRegistryBuilder B(TEXT("Q"));
		B.RegisterPath({ .Path { Mod }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Derived }, .Parent { Mod }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public, .ClassSuper { Base } });
		Registry.RegisterPackagePaths(B);
	}
	const uint32 DerivedIdx = Registry.FindPath(Derived).Index;
	Registry.RebuildIntervalLabelsNoLock();
	TestTrue(TEXT("Derived is-a Base while Base is a class"), Registry.IsClassNoLock(DerivedIdx, Registry.FindPath(Base).Index));

	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { Mod }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Base }, .Parent { Mod }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	Registry.RebuildIntervalLabelsNoLock(); // must not assert on Derived's live-but-non-class super
	TestFalse(TEXT("Derived no longer a subclass (Base is not a class)"), Registry.IsClassNoLock(DerivedIdx, Registry.FindPath(Base).Index));
	TestFalse(TEXT("Derived still registered"), Registry.FindPath(Derived).IsNull());
}

void FVersePathRegistryTestsBase::RunFunctionToClassChildReportedTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// TEDS skips children of a Function parent. When the parent changes from Function to Class, its unchanged children
	// become eligible but appear in neither Added nor Updated, so the registry must report them as updated. This includes a
	// child owned by another package, which has no descriptor in the batch and must be skipped by the reference fixup
	// rather than tripping check(PathDescPtr).
	const FStrongVersePath Root("/root");
	const FStrongVersePath F("/root/F");
	const FStrongVersePath Ch("/root/F/ch");
	const FStrongVersePath M("/root/F/M");

	FVersePathRegistry Registry;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { F }, .Parent { Root }, .Kind = EPathKind::Function, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Ch }, .Parent { F }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	{
		FRegistryBuilder Builder(TEXT("Q"));
		Builder.RegisterPath({ .Path { M }, .Parent { F }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	const FPathHandle H_Ch = Registry.FindPath(Ch);
	const FPathHandle H_M = Registry.FindPath(M);
	TestFalse(TEXT("/root/F/ch registered"), H_Ch.IsNull());
	TestFalse(TEXT("/root/F/M registered"), H_M.IsNull());

	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Root }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { F }, .Parent { Root }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Ch }, .Parent { F }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestFalse(TEXT("/root/F/ch still registered"), Registry.FindPath(Ch).IsNull());
	TestFalse(TEXT("/root/F/M still registered after the Function->Class update"), Registry.FindPath(M).IsNull());
	TestTrue(TEXT("/root/F/ch reported updated when its parent stopped being a Function"), Events.UpdatedPaths.Contains(H_Ch));
	TestTrue(TEXT("foreign child /root/F/M reported updated for TEDS re-eval"), Events.UpdatedPaths.Contains(H_M));
}

void FVersePathRegistryTestsBase::RunAliasSuperNotFollowedByInterfaceCheckTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// ClassSuper and TypeAliasTarget share storage. When a class is re-registered as an Alias, a surviving subclass's
	// ClassSuper still points at it while its shared field holds the alias target. The protected interface-implementor check
	// must not follow ClassSuper onto a non-class, or it would grant protected access through an unrelated class.
	const FStrongVersePath M("/M");
	const FStrongVersePath I("/M/I");
	const FStrongVersePath Secret("/M/I/secret");
	const FStrongVersePath T("/M/T");
	const FStrongVersePath Base("/M/Base");       // later re-registered as an Alias of T
	const FStrongVersePath Q("/Q");                // package roots must be modules
	const FStrongVersePath Derived("/Q/Derived");

	FVersePathRegistry Registry;

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { I }, .Parent { M }, .Kind = EPathKind::Interface, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Secret }, .Parent { I }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Protected });
		Builder.RegisterPath({ .Path { T }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.Interfaces = { I } });
		Builder.RegisterPath({ .Path { Base }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(Builder);
	}
	{
		FRegistryBuilder Builder(TEXT("Q"));
		Builder.RegisterPath({ .Path { Q }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Derived }, .Parent { Q }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.ClassSuper = Base });
		Registry.RegisterPackagePaths(Builder);
	}

	TestFalse(TEXT("Derived cannot read I's protected member initially"), Registry.CanRead(Derived, Secret));

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { M }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { I }, .Parent { M }, .Kind = EPathKind::Interface, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Secret }, .Parent { I }, .Kind = EPathKind::Data, .ReadAccess = EAccess::Protected });
		Builder.RegisterPath({ .Path { T }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public,
			.Interfaces = { I } });
		Builder.RegisterPath({ .Path { Base }, .Parent { M }, .Kind = EPathKind::Alias, .ReadAccess = EAccess::Public,
			.TypeAliasTarget = T });
		Registry.RegisterPackagePaths(Builder);
	}

	TestFalse(TEXT("Derived still cannot read I's protected member after Base becomes an Alias (no non-class super edge)"),
		Registry.CanRead(Derived, Secret));
}

// =====================================================================================================
// EpicInternalScope propagation across reparent/cull (security)
// =====================================================================================================

void FVersePathRegistryTestsBase::RunEpicInternalScopeReparentPropagationTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// EpicInternalScope is inherited from ancestors. When a module reparents out of an Epic-internal capable root, an
	// unchanged descendant must lose the flag, since CanAccess grants EpicInternal purely on the context path's flag. The
	// descendant must also be reported in UpdatedPaths so TEDS refreshes its derived access tag.
	const FStrongVersePath Internal("/internal");
	const FStrongVersePath Public("/public");
	const FStrongVersePath M("/internal/M");
	const FStrongVersePath C("/internal/M/C");
	const FStrongVersePath Secret("/internal/Secret");

	FVersePathRegistry Registry;
	Registry.DeclareEpicInternalCapableRoot(Internal);

	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Internal }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Public }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { M }, .Parent { Internal }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Secret }, .Parent { Internal }, .Kind = EPathKind::Data, .ReadAccess = EAccess::EpicInternal });
		Registry.RegisterPackagePaths(Builder);
	}

	const FPathHandle H_C = Registry.FindPath(C);
	TestFalse(TEXT("/internal/M/C registered"), H_C.IsNull());
	TestTrue(TEXT("C reads EpicInternal target while inside the capable root"), Registry.CanRead(C, Secret));
	{
		FPathData CData;
		if (TestTrue(TEXT("C readable"), Registry.TryGetPathData(C, CData)))
		{
			TestTrue(TEXT("C initially carries inherited EpicInternalScope"), CData.IsEpicInternalScope());
		}
	}

	FRegistryEvents Events;
	{
		FRegistryBuilder Builder(TEXT("P"));
		Builder.RegisterPath({ .Path { Internal }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Public }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { M }, .Parent { Public }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { C }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Builder.RegisterPath({ .Path { Secret }, .Parent { Internal }, .Kind = EPathKind::Data, .ReadAccess = EAccess::EpicInternal });
		Registry.RegisterPackagePaths(Builder, &Events);
	}

	TestFalse(TEXT("C loses EpicInternal access after its module leaves the capable root"), Registry.CanRead(C, Secret));
	{
		FPathData CData;
		if (TestTrue(TEXT("C readable after reparent"), Registry.TryGetPathData(C, CData)))
		{
			TestFalse(TEXT("C lost inherited EpicInternalScope after reparent"), CData.IsEpicInternalScope());
		}
	}
	TestTrue(TEXT("C reported in UpdatedPaths so TEDS refreshes its EpicInternal tag"), Events.UpdatedPaths.Contains(H_C));
}

void FVersePathRegistryTestsBase::RunEpicInternalScopeReparentCrossPackageTests()
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;

	// Reparenting a shared module out of an Epic-internal capable root must also clear EpicInternalScope on descendants
	// from other packages. The per-builder reconcile never revisits them, but the incremental bake recomputes the flag over
	// the full subtree.
	const FStrongVersePath Internal("/internal");
	const FStrongVersePath Public("/public");
	const FStrongVersePath M("/internal/M");
	const FStrongVersePath C("/internal/M/C");
	const FStrongVersePath Secret("/internal/Secret");

	FVersePathRegistry Registry;
	Registry.DeclareEpicInternalCapableRoot(Internal);
	{
		FRegistryBuilder B(TEXT("P"));
		B.RegisterPath({ .Path { Internal }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Public }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { M }, .Parent { Internal }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Secret }, .Parent { Internal }, .Kind = EPathKind::Data, .ReadAccess = EAccess::EpicInternal });
		Registry.RegisterPackagePaths(B);
	}
	{
		FRegistryBuilder B(TEXT("Q"));
		B.RegisterPath({ .Path { M }, .Parent { Internal }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { C }, .Parent { M }, .Kind = EPathKind::Class, .ReadAccess = EAccess::Public });
		Registry.RegisterPackagePaths(B);
	}
	TestTrue(TEXT("Q's class reads EpicInternal while M is under the capable root"), Registry.CanRead(C, Secret));

	{
		FRegistryBuilder B(TEXT("P")); // reparents M to /public without Q's class
		B.RegisterPath({ .Path { Internal }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Public }, .Parent {}, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { M }, .Parent { Public }, .Kind = EPathKind::Module, .ReadAccess = EAccess::Public });
		B.RegisterPath({ .Path { Secret }, .Parent { Internal }, .Kind = EPathKind::Data, .ReadAccess = EAccess::EpicInternal });
		Registry.RegisterPackagePaths(B);
	}
	TestFalse(TEXT("Q's class loses EpicInternal after the shared module leaves the capable root"), Registry.CanRead(C, Secret));
}


// =====================================================================================================
// Test case registrations (grouped to mirror the definitions above)
// =====================================================================================================

// Builder and core registration API
TEST_CASE("VersePathRegistry::Builder", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunBuilderTests();
}

// Access control, scoping, and EpicInternal access
TEST_CASE("VersePathRegistry::Accessibility", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunAccessibilityTests();
}
TEST_CASE("VersePathRegistry::DynamicFieldAccess", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunDynamicFieldAccessTests();
}
TEST_CASE("VersePathRegistry::EpicInternalScope", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEpicInternalScopeTests();
}
TEST_CASE("VersePathRegistry::EpicInternalCapableRootPayload", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEpicInternalCapableRootPayloadTests();
}
TEST_CASE("VersePathRegistry::IgnoreAccessSpecifiers", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunIgnoreAccessSpecifiersTests();
}
TEST_CASE("VersePathRegistry::IgnoreConstructorAccessSpecifier", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunIgnoreConstructorAccessSpecifierTests();
}

// Ancestor, parent, and derived-data parity
TEST_CASE("VersePathRegistry::DerivedDataParity", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunDerivedDataParityTests();
}
TEST_CASE("VersePathRegistry::AncestorParity", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunAncestorParityTests();
}
TEST_CASE("VersePathRegistry::ClassAncestorParity", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunClassAncestorParityTests();
}
TEST_CASE("VersePathRegistry::NonPublicAncestorParity", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunNonPublicAncestorParityTests();
}
TEST_CASE("VersePathRegistry::SharedPathAcrossBuilders", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSharedPathAcrossBuildersTests();
}

// Batch append ordering and shared-module reference counting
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
TEST_CASE("VersePathRegistry::RunArchiveSerialization", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunArchiveSerializationTests();
}

// Serialized path index stability and load/resave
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

// Cook strip and editor-optional serialization
TEST_CASE("VersePathRegistry::SerializedPathStripData", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathStripDataTests();
}
TEST_CASE("VersePathRegistry::SerializedPathReferenceCollector", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathReferenceCollectorTests();
}
TEST_CASE("VersePathRegistry::StrippedIndexRank", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunStrippedIndexRankTests();
}
TEST_CASE("VersePathRegistry::EditorOptionalDeltaResolution", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEditorOptionalDeltaResolutionTests();
}
TEST_CASE("VersePathRegistry::EditorOptionalRegistration", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEditorOptionalRegistrationTests();
}
TEST_CASE("VersePathRegistry::IsStrippable", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunIsStrippableTests();
}
TEST_CASE("VersePathRegistry::SerializedPathStripPreservedData", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSerializedPathStripPreservedDataTests();
}
TEST_CASE("VersePathRegistry::EditorOptionalPreservedData", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEditorOptionalPreservedDataTests();
}

// Re-registration events and handle stability
TEST_CASE("VersePathRegistry::RegisterUnregister", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunRegisterUnregisterTests();
}
TEST_CASE("VersePathRegistry::QueuedUnregistersFlushTogether", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunQueuedUnregistersFlushTogetherTests();
}
TEST_CASE("VersePathRegistry::BatchUnregister", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunBatchUnregisterTests();
}
TEST_CASE("VersePathRegistry::PathKindChangeOnReRegistration", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunPathKindChangeOnReRegistrationTests();
}
TEST_CASE("VersePathRegistry::HandleStability", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunHandleStabilityTests();
}
TEST_CASE("VersePathRegistry::UpdatedPathsAccuracy", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunUpdatedPathsAccuracyTests();
}
TEST_CASE("VersePathRegistry::NoOpReRegisterKeepsIntervalLabels", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunNoOpReRegisterKeepsIntervalLabelsTests();
}
TEST_CASE("VersePathRegistry::MultiBuilderConflictingDescriptor", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunMultiBuilderConflictingDescriptorTests();
}
TEST_CASE("VersePathRegistry::DuplicateScopeListDetected", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunDuplicateScopeListDetectedTests();
}
TEST_CASE("VersePathRegistry::AliasReRegisterNotSpuriousUpdate", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunAliasReRegisterNotSpuriousUpdateTests();
}
TEST_CASE("VersePathRegistry::UnresolvedReferenceReRegisterNotSpuriousUpdate", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunUnresolvedReferenceReRegisterNotSpuriousUpdateTests();
}
TEST_CASE("VersePathRegistry::UnresolvedReferenceResolvedByLaterBuilderInBatch", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunUnresolvedReferenceResolvedByLaterBuilderInBatchTests();
}

// Culling, references, and slot reuse
TEST_CASE("VersePathRegistry::CulledChild", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunCulledChildTests();
}
TEST_CASE("VersePathRegistry::StaleReferenceAfterCull", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunStaleReferenceAfterCullTests();
}
TEST_CASE("VersePathRegistry::CulledSuperClearedOnReconciledSubclass", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunCulledSuperClearedOnReconciledSubclassTests();
}
TEST_CASE("VersePathRegistry::StaleReferenceReport", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunStaleReferenceReportTests();
}
TEST_CASE("VersePathRegistry::FreedSlotDropsScopeGrants", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunFreedSlotDropsScopeGrantsTests();
}
TEST_CASE("VersePathRegistry::ScopeGrantFollowsModulePath", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunScopeGrantFollowsModulePathTests();
}

TEST_CASE("VersePathRegistry::ReusedSlotReferenceAlias", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunReusedSlotReferenceAliasTests();
}
TEST_CASE("VersePathRegistry::StaleChildIndexAfterModuleCull", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunStaleChildIndexAfterModuleCullTests();
}
TEST_CASE("VersePathRegistry::CulledModuleRedefinedAsNonModuleKept", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunCulledModuleRedefinedAsNonModuleKeptTests();
}
TEST_CASE("VersePathRegistry::CulledSharedModuleUnderNonModule", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunCulledSharedModuleUnderNonModuleTests();
}
TEST_CASE("VersePathRegistry::EmptyReRegisterClearsPackageRoots", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEmptyReRegisterClearsPackageRootsTests();
}

// Reparent, move between packages, and registry roots
TEST_CASE("VersePathRegistry::MoveBetweenPackagesKeepsHandles", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunMoveBetweenPackagesKeepsHandlesTests();
}
TEST_CASE("VersePathRegistry::MoveBetweenPackagesKeepsReferences", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunMoveBetweenPackagesKeepsReferencesTests();
}
TEST_CASE("VersePathRegistry::SameBatchReparentDetachesOldEdge", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSameBatchReparentDetachesOldEdgeTests();
}
TEST_CASE("VersePathRegistry::SentinelParentReRootedInBatch", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunSentinelParentReRootedInBatchTests();
}
TEST_CASE("VersePathRegistry::ReparentedRootNotDuplicatedInRoots", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunReparentedRootNotDuplicatedInRootsTests();
}

// Class super and kind-change edges
TEST_CASE("VersePathRegistry::CrossPackageSuperKindChange", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunCrossPackageSuperKindChangeTests();
}
TEST_CASE("VersePathRegistry::FunctionToClassChildReported", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunFunctionToClassChildReportedTests();
}
TEST_CASE("VersePathRegistry::AliasSuperNotFollowedByInterfaceCheck", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunAliasSuperNotFollowedByInterfaceCheckTests();
}

// EpicInternalScope propagation across reparent/cull (security)
TEST_CASE("VersePathRegistry::EpicInternalScopeReparentPropagation", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEpicInternalScopeReparentPropagationTests();
}
TEST_CASE("VersePathRegistry::EpicInternalScopeReparentCrossPackage", "[VersePathRegistry]")
{
	FVersePathRegistryTestsBase Tests;
	Tests.RunEpicInternalScopeReparentCrossPackageTests();
}
