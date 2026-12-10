// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Micro-benchmarks for FVersePathRegistry::CanRead / CanWrite / CanConstruct.
//
// These measure the per-call cost of an access check for the various access types and for paths with
// different data setups (access level, module distance, hierarchy depth, scope-list size). CanAccess is
// expected to be called hundreds of thousands of times at runtime, so the goal here is to establish a
// clear baseline for each scenario and make it easy to compare before/after for changes.
//
// What drives the cost (see FVersePathRegistry::CanAccessNoLock):
//   - Public       -> O(1), returns immediately. Baseline for "the cheapest an access check can be".
//   - Internal     -> GetModuleNoLock(Context) + GetModuleNoLock(Target) parent walks, then
//                     IsModuleSameOrChildOfNoLock. If not same-or-child, the full ancestor chain of the
//                     target is walked looking for a scoped parent. Cost grows with nesting depth and
//                     module distance -- this is the "many modules away" case the suite focuses on.
//   - Scoped       -> Internal cost + a linear scan of the target's scope-access list.
//   - Protected    -> GetScopeClassOrInterfaceNoLock walks for both context and target, then an
//                     IsClassNoLock / IsInterfaceNoLock walk up the inheritance chain.
//   - Private      -> GetScopeClassOrInterfaceNoLock walks + a single index compare.
//   - EpicInternal -> O(1) flag test.
//
// The benchmarks are driven through the public handle-based overloads (CanRead(FPathHandle, FPathHandle)
// etc.) so they measure the access-resolution logic (plus the uncontended read lock that every real call
// pays) without the Verse-path string hash. A couple of benchmarks additionally compare the path-based
// overloads to show the cost the string lookup adds on top.
//
// FVersePathRegistry's default constructor and RegisterPackagePaths are private, so -- exactly like the
// functional tests do through FVersePathRegistryTestsBase -- all registry construction and population
// happens inside FVersePathRegistryBenchmarksBase, which the registry friends (see VersePathRegistry.h).
//
// Run just these tests with:  FoundationTests "[VersePathRegistry][Perf]"

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/VersePath.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#include "TestHarness.h"

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

namespace
{
	using namespace UE::VersePathRegistry;
	using namespace UE::Core;
	using EAccess = EVerseAccessLevel;

	// Registers a single path with the builder. Fails the test if registration is rejected.
	void AddPath(
		FRegistryBuilder& Builder,
		const FString& Path,
		const FString& Parent,
		EPathKind Kind,
		EAccess ReadAccess = EAccess::Internal,
		EAccess WriteAccess = EAccess::Private,
		EAccess ConstructorAccess = EAccess::Private,
		EFlags Flags = EFlags::None,
		const FString& ClassSuper = FString(),
		const TArray<FString>& ReadScopeAccessPaths = {})
	{
		FRegistryBuilder::FPathDesc Desc;
		Desc.Path = FStrongVersePath(Path);
		if (!Parent.IsEmpty())
		{
			Desc.Parent = FStrongVersePath(Parent);
		}
		Desc.Kind = Kind;
		Desc.ReadAccess = ReadAccess;
		Desc.WriteAccess = WriteAccess;
		Desc.ConstructorAccess = ConstructorAccess;
		Desc.Flags = Flags;
		if (!ClassSuper.IsEmpty())
		{
			Desc.ClassSuper = FStrongVersePath(ClassSuper);
		}
		for (const FString& Scope : ReadScopeAccessPaths)
		{
			Desc.ReadScopeAccessPaths.Add(FStrongVersePath(Scope));
		}
		REQUIRE(Builder.RegisterPath(Desc));
	}

	// Looks up the handle for a path string that is expected to be registered.
	FPathHandle Handle(const FVersePathRegistry& Registry, const FString& Path)
	{
		const FPathHandle Found = Registry.FindPath(FStrongVersePath(Path));
		REQUIRE_FALSE(Found.IsNull());
		return Found;
	}

	// Builds Depth nested modules below Root (Root/<Seg>0/<Seg>1/...). Root must already be registered.
	// Returns the deepest module's path so callers can hang a class/member/context off the end of the chain.
	FString BuildModuleChain(FRegistryBuilder& Builder, const FString& Root, const TCHAR* Seg, int32 Depth)
	{
		FString Current = Root;
		for (int32 Level = 0; Level < Depth; ++Level)
		{
			const FString Parent = Current;
			Current = FString::Printf(TEXT("%s/%s%d"), *Current, Seg, Level);
			AddPath(Builder, Current, Parent, EPathKind::Module, EAccess::Public);
		}
		return Current;
	}

	// Shape constants for PopulatePackageTree, chosen for ~500 paths with real depth.
	//   root(/pkg) -> branch module -> NestedDepth module chain -> class -> member  (deepest member is 6 levels down).
	// Path count = 1 (root) + NumBranches * (1 branch + NestedDepth + ClassesPerBranch * (1 + DataPerClass + FuncsPerClass)).
	//            = 1 + 6 * (1 + 3 + 8 * (1 + 6 + 3)) = 1 + 6 * 84 = 505 paths.
	constexpr int32 TreeNumBranches     = 6;
	constexpr int32 TreeNestedDepth     = 3; // adds module-walk depth below each branch
	constexpr int32 TreeClassesPerBranch = 8;
	constexpr int32 TreeDataPerClass    = 6;
	constexpr int32 TreeFuncsPerClass   = 3;
	constexpr int32 TreeExpectedPaths   = 1 + TreeNumBranches * (1 + TreeNestedDepth
		+ TreeClassesPerBranch * (1 + TreeDataPerClass + TreeFuncsPerClass)); // == 505

	// Must stay deterministic, because re-registering a builder with an identical descriptor set is the no-op reconcile
	// that RunRegisterReRegisterUnchanged measures.
	void PopulatePackageTree(FRegistryBuilder& Builder)
	{
		AddPath(Builder, TEXT("/pkg"), FString(), EPathKind::Module, EAccess::Public);

		for (int32 BranchIndex = 0; BranchIndex < TreeNumBranches; ++BranchIndex)
		{
			const FString Branch = FString::Printf(TEXT("/pkg/B%d"), BranchIndex);
			AddPath(Builder, Branch, TEXT("/pkg"), EPathKind::Module, EAccess::Public);

			const FString DeepModule = BuildModuleChain(Builder, Branch, TEXT("m"), TreeNestedDepth);

			for (int32 ClassIndex = 0; ClassIndex < TreeClassesPerBranch; ++ClassIndex)
			{
				const FString Class = FString::Printf(TEXT("%s/C%d"), *DeepModule, ClassIndex);
				AddPath(Builder, Class, DeepModule, EPathKind::Class, EAccess::Public);

				for (int32 DataIndex = 0; DataIndex < TreeDataPerClass; ++DataIndex)
				{
					const FString Field = FString::Printf(TEXT("%s/d%d"), *Class, DataIndex);
					// Alternate Public/Internal so the bake/fixup sees a mix of access levels.
					const EAccess ReadAccess = (DataIndex % 2 == 0) ? EAccess::Internal : EAccess::Public;
					AddPath(Builder, Field, Class, EPathKind::Data, ReadAccess, EAccess::Public, EAccess::Private, EFlags::Var);
				}

				for (int32 FuncIndex = 0; FuncIndex < TreeFuncsPerClass; ++FuncIndex)
				{
					const FString Func = FString::Printf(TEXT("%s/f%d"), *Class, FuncIndex);
					AddPath(Builder, Func, Class, EPathKind::Function, EAccess::Internal);
				}
			}
		}
	}
} // namespace

// Friended by FVersePathRegistry so the benchmarks can default-construct a registry and populate it via
// the otherwise-private RegisterPackagePaths, mirroring FVersePathRegistryTestsBase for the functional tests.
// Each instance owns one standalone registry; a TEST_CASE builds one instance per scenario.
class FVersePathRegistryBenchmarksBase
{
public:
	void RunModuleDistance(int32 Depth, bool bFarContext);
	void RunAccessTypes();
	void RunAccessLevels();
	void RunProtectedInheritanceDepth(int32 ChainLength);
	void RunScopeListSize(int32 ScopeCount);
	void RunHandleVsPath();
	void RunRegisterReRegisterUnchanged();
	void RunRegisterInitial();
	void RunRegisterPlusOneLeaf();
	void RunRegisterSmallIntoLarge();

private:
	void Commit(UE::VersePathRegistry::FRegistryBuilder& Builder)
	{
		Registry.RegisterPackagePaths(Builder);
	}

	UE::VersePathRegistry::FVersePathRegistry Registry;
};

//////////////////////////////////////////////////////////////////////////
// Module-distance sweep: Read of an Internal member, context near vs. far.
//
// This is the scenario called out explicitly -- reading an Internal target where the context and target
// are many modules apart vs. right next to each other. "Near" short-circuits on the same-module check;
// "Far" pays both GetModule walks, a full IsModuleSameOrChildOf walk that returns false, and the ancestor
// scope walk up the entire target chain. Depth parameterizes how long each of those walks is.
//////////////////////////////////////////////////////////////////////////

void FVersePathRegistryBenchmarksBase::RunModuleDistance(int32 Depth, bool bFarContext)
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder Builder(TEXT("BenchDistance"));
	AddPath(Builder, TEXT("/bench"), FString(), EPathKind::Module, EAccess::Public);

	// Target: a class with an Internal data member at the bottom of a module chain.
	const FString TargetModule = BuildModuleChain(Builder, TEXT("/bench"), TEXT("m"), Depth);
	const FString TargetClass = TargetModule + TEXT("/TgtClass");
	AddPath(Builder, TargetClass, TargetModule, EPathKind::Class, EAccess::Public);
	const FString TargetPath = TargetClass + TEXT("/Field");
	AddPath(Builder, TargetPath, TargetClass, EPathKind::Data, EAccess::Internal);

	// Context: either a function inside the target's module (near) or in a separate sibling chain (far).
	FString ContextPath;
	if (bFarContext)
	{
		const FString ContextModule = BuildModuleChain(Builder, TEXT("/bench"), TEXT("n"), Depth);
		ContextPath = ContextModule + TEXT("/CtxFn");
		AddPath(Builder, ContextPath, ContextModule, EPathKind::Function, EAccess::Internal);
	}
	else
	{
		ContextPath = TargetModule + TEXT("/CtxFn");
		AddPath(Builder, ContextPath, TargetModule, EPathKind::Function, EAccess::Internal);
	}

	Commit(Builder);

	const FPathHandle Context = Handle(Registry, ContextPath);
	const FPathHandle Target = Handle(Registry, TargetPath);

	// Sanity: near context shares the module (readable); far context is in another module (not readable).
	REQUIRE(Registry.CanRead(Context, Target) == !bFarContext);

	BENCHMARK("CanRead (handles)")
	{
		return Registry.CanRead(Context, Target);
	};
}

TEST_CASE("VersePathRegistry::Perf::Read::Internal::Near::Depth2", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunModuleDistance(/*Depth*/ 2, /*bFarContext*/ false);
}

TEST_CASE("VersePathRegistry::Perf::Read::Internal::Near::Depth24", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunModuleDistance(/*Depth*/ 24, /*bFarContext*/ false);
}

TEST_CASE("VersePathRegistry::Perf::Read::Internal::Far::Depth2", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunModuleDistance(/*Depth*/ 2, /*bFarContext*/ true);
}

TEST_CASE("VersePathRegistry::Perf::Read::Internal::Far::Depth8", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunModuleDistance(/*Depth*/ 8, /*bFarContext*/ true);
}

TEST_CASE("VersePathRegistry::Perf::Read::Internal::Far::Depth24", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunModuleDistance(/*Depth*/ 24, /*bFarContext*/ true);
}

//////////////////////////////////////////////////////////////////////////
// Access-type comparison on a fixed, moderately-nested shape.
//
// Holds the data shape constant and varies only the operation (Read / Write / Construct) so the relative
// cost of each access type is directly comparable. The target is reachable (checks return true) so the
// full resolution path runs rather than an early reject.
//////////////////////////////////////////////////////////////////////////

void FVersePathRegistryBenchmarksBase::RunAccessTypes()
{
	using namespace UE::VersePathRegistry;

	// Shape (all under one module, so Internal checks resolve true via the same-module short-circuit):
	//   /bench/A/Klass (class, public, constructable)
	//     /Field  (var data: read public, write public)   <- Read/Write target
	//     /Method (function)                               <- context
	FRegistryBuilder Builder(TEXT("BenchAccessType"));
	AddPath(Builder, TEXT("/bench"), FString(), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/A"), TEXT("/bench"), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/A/Klass"), TEXT("/bench/A"), EPathKind::Class,
		/*Read*/ EAccess::Public, /*Write*/ EAccess::Private, /*Construct*/ EAccess::Public);
	AddPath(Builder, TEXT("/bench/A/Klass/Field"), TEXT("/bench/A/Klass"), EPathKind::Data,
		/*Read*/ EAccess::Public, /*Write*/ EAccess::Public, /*Construct*/ EAccess::Private, EFlags::Var);
	AddPath(Builder, TEXT("/bench/A/Klass/Method"), TEXT("/bench/A/Klass"), EPathKind::Function, EAccess::Internal);
	Commit(Builder);

	const FPathHandle Context = Handle(Registry, TEXT("/bench/A/Klass/Method"));
	const FPathHandle Field = Handle(Registry, TEXT("/bench/A/Klass/Field"));
	const FPathHandle Klass = Handle(Registry, TEXT("/bench/A/Klass"));

	REQUIRE(Registry.CanRead(Context, Field));
	REQUIRE(Registry.CanWrite(Context, Field));
	REQUIRE(Registry.CanConstruct(Context, Klass));

	BENCHMARK("CanRead")
	{
		return Registry.CanRead(Context, Field);
	};

	BENCHMARK("CanWrite")
	{
		return Registry.CanWrite(Context, Field);
	};

	BENCHMARK("CanConstruct")
	{
		return Registry.CanConstruct(Context, Klass);
	};
}

TEST_CASE("VersePathRegistry::Perf::AccessType", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunAccessTypes();
}

//////////////////////////////////////////////////////////////////////////
// Access-level comparison.
//
// One registry holding a target member for each access level, plus the contexts needed to exercise the
// real work for each (a function in a different module, a subclass method, a same-class method, ...).
// Lets you see the relative cost of Public vs. Internal vs. Scoped vs. Protected vs. Private in one place.
//////////////////////////////////////////////////////////////////////////

void FVersePathRegistryBenchmarksBase::RunAccessLevels()
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder Builder(TEXT("BenchAccessLevel"));
	AddPath(Builder, TEXT("/bench"), FString(), EPathKind::Module, EAccess::Public);

	// Module A: the reference site for the cross-module checks.
	AddPath(Builder, TEXT("/bench/A"), TEXT("/bench"), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/A/ctxFn"), TEXT("/bench/A"), EPathKind::Function, EAccess::Internal);
	AddPath(Builder, TEXT("/bench/A/internSame"), TEXT("/bench/A"), EPathKind::Data, EAccess::Internal);

	// Scope modules referenced by the Scoped-miss list, so their handles resolve to valid registry entries.
	AddPath(Builder, TEXT("/bench/C"), TEXT("/bench"), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/D"), TEXT("/bench"), EPathKind::Module, EAccess::Public);

	// Module B: the definition site for most targets.
	AddPath(Builder, TEXT("/bench/B"), TEXT("/bench"), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/B/pub"), TEXT("/bench/B"), EPathKind::Data, EAccess::Public);
	AddPath(Builder, TEXT("/bench/B/internFar"), TEXT("/bench/B"), EPathKind::Data, EAccess::Internal);
	AddPath(Builder, TEXT("/bench/B/scopedHit"), TEXT("/bench/B"), EPathKind::Data,
		EAccess::Scoped, EAccess::Private, EAccess::Private, EFlags::None, FString(),
		{ TEXT("/bench/A") });
	AddPath(Builder, TEXT("/bench/B/scopedMiss"), TEXT("/bench/B"), EPathKind::Data,
		EAccess::Scoped, EAccess::Private, EAccess::Private, EFlags::None, FString(),
		{ TEXT("/bench/C"), TEXT("/bench/D") });

	// Class hierarchy for the Protected / Private checks.
	AddPath(Builder, TEXT("/bench/B/Base"), TEXT("/bench/B"), EPathKind::Class, EAccess::Public);
	AddPath(Builder, TEXT("/bench/B/Base/prot"), TEXT("/bench/B/Base"), EPathKind::Data, EAccess::Protected);
	AddPath(Builder, TEXT("/bench/B/Base/priv"), TEXT("/bench/B/Base"), EPathKind::Data, EAccess::Private);
	AddPath(Builder, TEXT("/bench/B/Base/ownFn"), TEXT("/bench/B/Base"), EPathKind::Function, EAccess::Internal);
	AddPath(Builder, TEXT("/bench/B/Sub"), TEXT("/bench/B"), EPathKind::Class, EAccess::Public,
		EAccess::Private, EAccess::Private, EFlags::None, /*ClassSuper*/ TEXT("/bench/B/Base"));
	AddPath(Builder, TEXT("/bench/B/Sub/method"), TEXT("/bench/B/Sub"), EPathKind::Function, EAccess::Internal);

	Commit(Builder);

	const FPathHandle ContextInModuleA = Handle(Registry, TEXT("/bench/A/ctxFn"));
	const FPathHandle ContextSubMethod = Handle(Registry, TEXT("/bench/B/Sub/method"));
	const FPathHandle ContextBaseMethod = Handle(Registry, TEXT("/bench/B/Base/ownFn"));

	const FPathHandle TargetPublic = Handle(Registry, TEXT("/bench/B/pub"));
	const FPathHandle TargetInternalSame = Handle(Registry, TEXT("/bench/A/internSame"));
	const FPathHandle TargetInternalFar = Handle(Registry, TEXT("/bench/B/internFar"));
	const FPathHandle TargetScopedHit = Handle(Registry, TEXT("/bench/B/scopedHit"));
	const FPathHandle TargetScopedMiss = Handle(Registry, TEXT("/bench/B/scopedMiss"));
	const FPathHandle TargetProtected = Handle(Registry, TEXT("/bench/B/Base/prot"));
	const FPathHandle TargetPrivate = Handle(Registry, TEXT("/bench/B/Base/priv"));

	// Confirm each scenario resolves the way the benchmark name implies before measuring it.
	REQUIRE(Registry.CanRead(ContextInModuleA, TargetPublic));
	REQUIRE(Registry.CanRead(ContextInModuleA, TargetInternalSame));
	REQUIRE_FALSE(Registry.CanRead(ContextInModuleA, TargetInternalFar));
	REQUIRE(Registry.CanRead(ContextInModuleA, TargetScopedHit));
	REQUIRE_FALSE(Registry.CanRead(ContextInModuleA, TargetScopedMiss));
	REQUIRE(Registry.CanRead(ContextSubMethod, TargetProtected));
	REQUIRE(Registry.CanRead(ContextBaseMethod, TargetPrivate));

	BENCHMARK("Public")
	{
		return Registry.CanRead(ContextInModuleA, TargetPublic);
	};

	BENCHMARK("Internal (same module, true)")
	{
		return Registry.CanRead(ContextInModuleA, TargetInternalSame);
	};

	BENCHMARK("Internal (other module, false)")
	{
		return Registry.CanRead(ContextInModuleA, TargetInternalFar);
	};

	BENCHMARK("Scoped (list hit, true)")
	{
		return Registry.CanRead(ContextInModuleA, TargetScopedHit);
	};

	BENCHMARK("Scoped (list miss, false)")
	{
		return Registry.CanRead(ContextInModuleA, TargetScopedMiss);
	};

	BENCHMARK("Protected (subclass, true)")
	{
		return Registry.CanRead(ContextSubMethod, TargetProtected);
	};

	BENCHMARK("Private (same class, true)")
	{
		return Registry.CanRead(ContextBaseMethod, TargetPrivate);
	};
}

TEST_CASE("VersePathRegistry::Perf::AccessLevel", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunAccessLevels();
}

//////////////////////////////////////////////////////////////////////////
// Protected inheritance-depth sweep.
//
// Protected access resolves through IsClassNoLock, which walks the ClassSuper chain from the context class
// up to the class that owns the target member. This isolates the cost of that walk as the inheritance
// chain gets longer.
//////////////////////////////////////////////////////////////////////////

void FVersePathRegistryBenchmarksBase::RunProtectedInheritanceDepth(int32 ChainLength)
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder Builder(TEXT("BenchProtectedDepth"));
	AddPath(Builder, TEXT("/bench"), FString(), EPathKind::Module, EAccess::Public);

	// Base class owns the protected member; a chain of subclasses derives from it.
	AddPath(Builder, TEXT("/bench/C0"), TEXT("/bench"), EPathKind::Class, EAccess::Public);
	AddPath(Builder, TEXT("/bench/C0/prot"), TEXT("/bench/C0"), EPathKind::Data, EAccess::Protected);

	FString Previous = TEXT("/bench/C0");
	for (int32 Level = 1; Level <= ChainLength; ++Level)
	{
		const FString Class = FString::Printf(TEXT("/bench/C%d"), Level);
		AddPath(Builder, Class, TEXT("/bench"), EPathKind::Class, EAccess::Public,
			EAccess::Private, EAccess::Private, EFlags::None, /*ClassSuper*/ Previous);
		Previous = Class;
	}

	// Context is a method on the deepest subclass.
	const FString ContextMethod = Previous + TEXT("/method");
	AddPath(Builder, ContextMethod, Previous, EPathKind::Function, EAccess::Internal);

	Commit(Builder);

	const FPathHandle Context = Handle(Registry, ContextMethod);
	const FPathHandle Target = Handle(Registry, TEXT("/bench/C0/prot"));
	REQUIRE(Registry.CanRead(Context, Target));

	BENCHMARK("CanRead (protected, deep inheritance)")
	{
		return Registry.CanRead(Context, Target);
	};
}

TEST_CASE("VersePathRegistry::Perf::Read::Protected::Chain1", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunProtectedInheritanceDepth(/*ChainLength*/ 1);
}

TEST_CASE("VersePathRegistry::Perf::Read::Protected::Chain16", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunProtectedInheritanceDepth(/*ChainLength*/ 16);
}

//////////////////////////////////////////////////////////////////////////
// Scope-list size sweep.
//
// Scoped access that misses scans the entire scope-access list before falling through to the ancestor
// walk. This measures how the scan cost grows with the number of granted scopes (worst case: a miss, so
// the whole list is visited).
//////////////////////////////////////////////////////////////////////////

void FVersePathRegistryBenchmarksBase::RunScopeListSize(int32 ScopeCount)
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder Builder(TEXT("BenchScopeList"));
	AddPath(Builder, TEXT("/bench"), FString(), EPathKind::Module, EAccess::Public);

	// Reference site.
	AddPath(Builder, TEXT("/bench/Ref"), TEXT("/bench"), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/Ref/ctxFn"), TEXT("/bench/Ref"), EPathKind::Function, EAccess::Internal);

	// A pile of scope modules, none of which is /bench/Ref, so the lookup misses and scans them all.
	TArray<FString> Scopes;
	Scopes.Reserve(ScopeCount);
	for (int32 Index = 0; Index < ScopeCount; ++Index)
	{
		const FString ScopeModule = FString::Printf(TEXT("/bench/S%d"), Index);
		AddPath(Builder, ScopeModule, TEXT("/bench"), EPathKind::Module, EAccess::Public);
		Scopes.Add(ScopeModule);
	}

	AddPath(Builder, TEXT("/bench/Def"), TEXT("/bench"), EPathKind::Module, EAccess::Public);
	AddPath(Builder, TEXT("/bench/Def/scoped"), TEXT("/bench/Def"), EPathKind::Data,
		EAccess::Scoped, EAccess::Private, EAccess::Private, EFlags::None, FString(), Scopes);

	Commit(Builder);

	const FPathHandle Context = Handle(Registry, TEXT("/bench/Ref/ctxFn"));
	const FPathHandle Target = Handle(Registry, TEXT("/bench/Def/scoped"));
	REQUIRE_FALSE(Registry.CanRead(Context, Target));

	BENCHMARK("CanRead (scoped, list miss)")
	{
		return Registry.CanRead(Context, Target);
	};
}

TEST_CASE("VersePathRegistry::Perf::Read::Scoped::List1", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunScopeListSize(/*ScopeCount*/ 1);
}

TEST_CASE("VersePathRegistry::Perf::Read::Scoped::List32", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunScopeListSize(/*ScopeCount*/ 32);
}

//////////////////////////////////////////////////////////////////////////
// Handle vs. path overload: the cost the Verse-path string lookup adds.
//
// Runtime callers may hold either resolved handles or raw Verse paths. The handle overload only validates
// two handles before running the access logic; the path overload additionally hashes and looks up both
// paths in PathToPathDataIndex. Measuring both on the same scenario quantifies that lookup overhead.
//////////////////////////////////////////////////////////////////////////

void FVersePathRegistryBenchmarksBase::RunHandleVsPath()
{
	using namespace UE::VersePathRegistry;

	// Use a far/deep Internal case so the access work is non-trivial relative to the lookup.
	constexpr int32 Depth = 8;
	FRegistryBuilder Builder(TEXT("BenchHandleVsPath"));
	AddPath(Builder, TEXT("/bench"), FString(), EPathKind::Module, EAccess::Public);

	const FString TargetModule = BuildModuleChain(Builder, TEXT("/bench"), TEXT("m"), Depth);
	const FString TargetClass = TargetModule + TEXT("/TgtClass");
	AddPath(Builder, TargetClass, TargetModule, EPathKind::Class, EAccess::Public);
	const FString TargetPath = TargetClass + TEXT("/Field");
	AddPath(Builder, TargetPath, TargetClass, EPathKind::Data, EAccess::Internal);

	const FString ContextModule = BuildModuleChain(Builder, TEXT("/bench"), TEXT("n"), Depth);
	const FString ContextPath = ContextModule + TEXT("/CtxFn");
	AddPath(Builder, ContextPath, ContextModule, EPathKind::Function, EAccess::Internal);

	Commit(Builder);

	const FStrongVersePath ContextVersePath(ContextPath);
	const FStrongVersePath TargetVersePath(TargetPath);
	const FPathHandle Context = Handle(Registry, ContextPath);
	const FPathHandle Target = Handle(Registry, TargetPath);

	BENCHMARK("CanRead (handles)")
	{
		return Registry.CanRead(Context, Target);
	};

	BENCHMARK("CanRead (verse paths)")
	{
		return Registry.CanRead(ContextVersePath, TargetVersePath);
	};

	BENCHMARK("FindPath (context)")
	{
		return Registry.FindPath(ContextVersePath);
	};
}

TEST_CASE("VersePathRegistry::Perf::HandleVsPath", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunHandleVsPath();
}

//////////////////////////////////////////////////////////////////////////
// Registration cost of (re)registering a ~500-path package.
//
// These measure RegisterPackagePaths itself rather than the per-call access checks above. Registration reconciles
// in place, so the hot boot path is re-registering a package whose paths are already present and unchanged. Nothing
// is culled and nothing is reported, but the reconcile still walks every builder path (PathDataMatchesDescNoLock).
// The tree is the shape built by PopulatePackageTree.
//
// Each benchmark returns a count so the optimizer can't elide the RegisterPackagePaths call.
//////////////////////////////////////////////////////////////////////////

// (1) The key metric, re-registering an identical builder into an already-populated registry.
void FVersePathRegistryBenchmarksBase::RunRegisterReRegisterUnchanged()
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder Builder(TEXT("BenchRegister"));
	PopulatePackageTree(Builder);
	REQUIRE(Builder.Num() == TreeExpectedPaths);

	// Re-committing the same builder is valid because RegisterPackagePaths only rebuilds the builder's hierarchy cache and
	// never mutates its descriptors, so every iteration runs the same no-change reconcile.
	Commit(Builder);
	REQUIRE(Registry.Num() == TreeExpectedPaths);

	BENCHMARK("RegisterPackagePaths re-register unchanged (N=505)")
	{
		Commit(Builder);
		return Registry.Num();
	};
}

TEST_CASE("VersePathRegistry::Perf::Register::ReRegisterUnchanged", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunRegisterReRegisterUnchanged();
}

// (2) Initial register into a fresh registry. Includes the FVersePathRegistry construction cost in each iteration
// (a local registry is constructible here only because this class is a registry friend).
void FVersePathRegistryBenchmarksBase::RunRegisterInitial()
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder Builder(TEXT("BenchRegister"));
	PopulatePackageTree(Builder);
	REQUIRE(Builder.Num() == TreeExpectedPaths);

	BENCHMARK("RegisterPackagePaths initial (N=505)")
	{
		FVersePathRegistry Local;
		Local.RegisterPackagePaths(Builder);
		return Local.Num();
	};
}

TEST_CASE("VersePathRegistry::Perf::Register::Initial", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunRegisterInitial();
}

// (3) Re-register the package with one extra data leaf. The leaf is added once before measuring, so iterations measure
// steady-state re-registration of the 506-path tree, not the cost of one insert.
void FVersePathRegistryBenchmarksBase::RunRegisterPlusOneLeaf()
{
	using namespace UE::VersePathRegistry;

	FRegistryBuilder BaseBuilder(TEXT("BenchRegister"));
	PopulatePackageTree(BaseBuilder);
	Commit(BaseBuilder);
	REQUIRE(Registry.Num() == TreeExpectedPaths);

	FRegistryBuilder BuilderPlusOne(TEXT("BenchRegister"));
	PopulatePackageTree(BuilderPlusOne);
	const FString ExtraClass = FString::Printf(TEXT("/pkg/B0/m0/m1/m2/C0")); // a class that PopulatePackageTree created
	const FString ExtraLeaf = ExtraClass + TEXT("/dExtra");
	AddPath(BuilderPlusOne, ExtraLeaf, ExtraClass, EPathKind::Data, EAccess::Internal, EAccess::Public, EAccess::Private, EFlags::Var);
	REQUIRE(BuilderPlusOne.Num() == TreeExpectedPaths + 1);

	// Committed outside BENCHMARK because --skip-benchmarks does not run the BENCHMARK body, and the final REQUIRE
	// must still hold.
	Commit(BuilderPlusOne);
	REQUIRE(Registry.Num() == TreeExpectedPaths + 1);

	BENCHMARK("RegisterPackagePaths re-register steady-state (N=506)")
	{
		Commit(BuilderPlusOne);
		return Registry.Num();
	};

	REQUIRE(Registry.Num() == TreeExpectedPaths + 1);
}

TEST_CASE("VersePathRegistry::Perf::Register::ReRegisterPlusOneLeaf", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunRegisterPlusOneLeaf();
}

// (4) The realistic boot case, which re-registers a small package into a large registry (~5000 paths over many packages).
// The builder is tiny relative to the registry, so any per-registration cost that scales with registry size rather than
// with the delta dominates here.
void FVersePathRegistryBenchmarksBase::RunRegisterSmallIntoLarge()
{
	using namespace UE::VersePathRegistry;

	// 50 packages x 101 paths (root + 10 x (module + class + 6 data + 2 functions)) = 5050 paths.
	constexpr int32 NumBigPackages = 50;
	for (int32 PackageIndex = 0; PackageIndex < NumBigPackages; ++PackageIndex)
	{
		FRegistryBuilder Big(*FString::Printf(TEXT("BigPkg%d"), PackageIndex));
		const FString Root = FString::Printf(TEXT("/big%d"), PackageIndex);
		AddPath(Big, Root, FString(), EPathKind::Module, EAccess::Public);
		for (int32 ModuleIndex = 0; ModuleIndex < 10; ++ModuleIndex)
		{
			const FString Module = FString::Printf(TEXT("%s/m%d"), *Root, ModuleIndex);
			AddPath(Big, Module, Root, EPathKind::Module, EAccess::Public);
			const FString Class = Module + TEXT("/C");
			AddPath(Big, Class, Module, EPathKind::Class, EAccess::Public);
			for (int32 DataIndex = 0; DataIndex < 6; ++DataIndex)
			{
				AddPath(Big, FString::Printf(TEXT("%s/d%d"), *Class, DataIndex), Class, EPathKind::Data,
					EAccess::Internal, EAccess::Public, EAccess::Private, EFlags::Var);
			}
			for (int32 FuncIndex = 0; FuncIndex < 2; ++FuncIndex)
			{
				AddPath(Big, FString::Printf(TEXT("%s/f%d"), *Class, FuncIndex), Class, EPathKind::Function, EAccess::Internal);
			}
		}
		Commit(Big);
	}
	const int32 BigTotal = Registry.Num();
	REQUIRE(BigTotal > 4000);

	FRegistryBuilder Small(TEXT("SmallPkg"));
	AddPath(Small, TEXT("/small"), FString(), EPathKind::Module, EAccess::Public);
	AddPath(Small, TEXT("/small/m"), TEXT("/small"), EPathKind::Module, EAccess::Public);
	AddPath(Small, TEXT("/small/m/C"), TEXT("/small/m"), EPathKind::Class, EAccess::Public);
	for (int32 DataIndex = 0; DataIndex < 5; ++DataIndex)
	{
		AddPath(Small, FString::Printf(TEXT("/small/m/C/d%d"), DataIndex), TEXT("/small/m/C"), EPathKind::Data,
			EAccess::Internal, EAccess::Public, EAccess::Private, EFlags::Var);
	}
	AddPath(Small, TEXT("/small/m/C/f"), TEXT("/small/m/C"), EPathKind::Function, EAccess::Internal);

	// Seed once so the measured iterations are no-change re-registers.
	Commit(Small);
	REQUIRE(Registry.Num() == BigTotal + Small.Num());

	BENCHMARK("RegisterPackagePaths small package re-register into large registry (small=9, registry~5050)")
	{
		Commit(Small);
		return Registry.Num();
	};
}

TEST_CASE("VersePathRegistry::Perf::Register::ReRegisterSmallIntoLarge", "[VersePathRegistry][Perf]")
{
	FVersePathRegistryBenchmarksBase Bench;
	Bench.RunRegisterSmallIntoLarge();
}
