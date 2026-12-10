// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSubobjectAccessTest.h"

#if WITH_TESTS

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseSubobjectAccessTest)

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"

#include "AutoRTFM.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

using namespace UE::VersePathRegistry;
using namespace UE::Core;
using namespace UE::AccessSpecifier;

DEFINE_LOG_CATEGORY_STATIC(LogVerseSubobjectAccessTest, Log, All);

// Registers test scope paths with the global registry and unregisters them on destruction.
class FVerseSubobjectAccessTestRegistryHelper
{
public:
	static constexpr const TCHAR* GrantedModulePath = TEXT("/verse.org/VerseSubobjectAccessTest/Granted");
	static constexpr const TCHAR* DeniedModulePath = TEXT("/verse.org/VerseSubobjectAccessTest/Denied");

	FWeakVersePath GrantedCallerPath;
	FWeakVersePath DeniedCallerPath;

	FVerseSubobjectAccessTestRegistryHelper()
	{
		FRegistryBuilder Builder = MakeBuilder();
		FVersePathRegistry::Get().RegisterPackagePaths(Builder);

		GrantedCallerPath = FStrongVersePath(GrantedModulePath).ToWeak();
		DeniedCallerPath = FStrongVersePath(DeniedModulePath).ToWeak();

		UE_LOGF(LogVerseSubobjectAccessTest, Display, "Helper: registered package 'VerseSubobjectAccessTestPackage'; Granted='%ls', Denied='%ls'", GrantedModulePath, DeniedModulePath);
	}

	~FVerseSubobjectAccessTestRegistryHelper()
	{
		FVersePathRegistry::Get().UnregisterPackagePaths(PackageName);
	}

	// Only this class is friended by the registry, so other test helpers register through it.
	static void RegisterPackage(FRegistryBuilder& Builder) { FVersePathRegistry::Get().RegisterPackagePaths(Builder); }
	static void UnregisterPackage(const FName InPackageName) { FVersePathRegistry::Get().UnregisterPackagePaths(InPackageName); }

private:
	static inline const FName PackageName = FName(TEXT("VerseSubobjectAccessTestPackage"));

	static FRegistryBuilder MakeBuilder()
	{
		FRegistryBuilder Builder(PackageName);
		
		Builder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org/VerseSubobjectAccessTest")), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(GrantedModulePath), .Parent = FStrongVersePath(TEXT("/verse.org/VerseSubobjectAccessTest")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(DeniedModulePath), .Parent = FStrongVersePath(TEXT("/verse.org/VerseSubobjectAccessTest")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		return Builder;
	}
};

TEST_CASE("UE::CoreUObject::VerseSubobjectAccess::RuntimeVerseAccessRebuild", "[CoreUObject][Verse]")
{
	FVerseSubobjectAccessTestRegistryHelper Helper;

	SECTION("Scoped access grants callers inside a listed scope and denies callers outside it")
	{
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[RuntimeVerseAccessRebuild] Scoped(Granted): checking Granted and Denied callers");

		FVerseAccessSpecifier Specifier(EVerseAccessLevel::Scoped, { FVerseSubobjectAccessTestRegistryHelper::GrantedModulePath });

		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(Specifier);

		const bool bGrantedResult = RuntimeAccess.IsAccessibleBy(Helper.GrantedCallerPath);
		const bool bDeniedResult = RuntimeAccess.IsAccessibleBy(Helper.DeniedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "  GrantedCaller.IsAccessibleBy=%ls (expected true), DeniedCaller.IsAccessibleBy=%ls (expected false)",
			bGrantedResult ? TEXT("true") : TEXT("false"), bDeniedResult ? TEXT("true") : TEXT("false"));

		CHECK(bGrantedResult);
		CHECK_FALSE(bDeniedResult);
	}

	SECTION("A caller without a Verse path is denied scoped access")
	{
		// The invalid caller is the point of this test, so the registry's missing-context warning is expected and silenced.
		FLogScopedVerbosityOverride SuppressMissingCallerWarning(&LogVersePathRegistry, ELogVerbosity::Fatal);
		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { FVerseSubobjectAccessTestRegistryHelper::GrantedModulePath }));

		const bool bResult = RuntimeAccess.IsAccessibleBy(InvalidVersePathHandle);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[RuntimeVerseAccessRebuild] Scoped(Granted) with invalid caller: IsAccessibleBy=%ls (expected false)", bResult ? TEXT("true") : TEXT("false"));
		CHECK_FALSE(bResult);
	}

	SECTION("Rebuild denies all callers when no authored scope resolves to a valid path")
	{
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[RuntimeVerseAccessRebuild] Scoped('not a valid verse path'): expecting the scope to be dropped and access denied");

		FVerseAccessSpecifier Specifier(EVerseAccessLevel::Scoped, { TEXT("not a valid verse path") });

		// The invalid scope is the point of this test, so its error log is expected and silenced.
		FLogScopedVerbosityOverride SuppressInvalidScopeError(&LogVerseSubobjectAccess, ELogVerbosity::Fatal);
		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(Specifier);

		// Scopes were authored but none resolved, so the field fails closed instead of defaulting to Public.
		const bool bResult = RuntimeAccess.IsAccessibleBy(Helper.GrantedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "  GrantedCaller.IsAccessibleBy=%ls (expected false, unresolved scopes fail closed)", bResult ? TEXT("true") : TEXT("false"));

		CHECK_FALSE(bResult);
	}

	SECTION("A scope-based level with no authored scopes denies every caller instead of defaulting to Public")
	{
		// Each level below is built with no scope on purpose, so the empty-scope warning is expected and silenced.
		FLogScopedVerbosityOverride SuppressEmptyScopeWarning(&LogVerseSubobjectAccess, ELogVerbosity::Fatal);
		for (EVerseAccessLevel AccessLevel : { EVerseAccessLevel::Internal, EVerseAccessLevel::Protected, EVerseAccessLevel::Private, EVerseAccessLevel::Scoped })
		{
			UE_LOGF(LogVerseSubobjectAccessTest, Display, "[RuntimeVerseAccessRebuild] Level %d with no scopes: expecting access denied", static_cast<int32>(AccessLevel));

			FRuntimeVerseAccessSpecifier RuntimeAccess;
			RuntimeAccess.Rebuild(FVerseAccessSpecifier(AccessLevel));

			CHECK_FALSE(RuntimeAccess.IsAccessibleBy(Helper.GrantedCallerPath));
			CHECK_FALSE(RuntimeAccess.IsAccessibleBy(Helper.DeniedCallerPath));
		}
	}

	SECTION("Rebuild replaces previously cached scopes rather than accumulating them")
	{
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[RuntimeVerseAccessRebuild] Rebuild(Granted) then Rebuild(Denied): expecting the cache to flip, not accumulate");

		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { FVerseSubobjectAccessTestRegistryHelper::GrantedModulePath }));
		const bool bAfterFirstRebuild = RuntimeAccess.IsAccessibleBy(Helper.GrantedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "  After Rebuild(Granted): GrantedCaller.IsAccessibleBy=%ls (expected true)", bAfterFirstRebuild ? TEXT("true") : TEXT("false"));
		CHECK(bAfterFirstRebuild);

		RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { FVerseSubobjectAccessTestRegistryHelper::DeniedModulePath }));
		const bool bGrantedAfterSecondRebuild = RuntimeAccess.IsAccessibleBy(Helper.GrantedCallerPath);
		const bool bDeniedAfterSecondRebuild = RuntimeAccess.IsAccessibleBy(Helper.DeniedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "  After Rebuild(Denied): GrantedCaller.IsAccessibleBy=%ls (expected false), DeniedCaller.IsAccessibleBy=%ls (expected true)",
			bGrantedAfterSecondRebuild ? TEXT("true") : TEXT("false"), bDeniedAfterSecondRebuild ? TEXT("true") : TEXT("false"));

		CHECK_FALSE(bGrantedAfterSecondRebuild);
		CHECK(bDeniedAfterSecondRebuild);
	}
}

// Registers a module tree for probing how a scope path behaves relative to the Verse compiler's cross-module reference rules.
class FVerseSubobjectScopeContainmentRegistryHelper
{
public:
	static constexpr const TCHAR* RootModulePath = TEXT("/verse.org/VerseSubobjectScopeContainmentTest");
	static constexpr const TCHAR* InternalScopePath = TEXT("/verse.org/VerseSubobjectScopeContainmentTest/InternalScope");
	static constexpr const TCHAR* InternalScopeChildPath = TEXT("/verse.org/VerseSubobjectScopeContainmentTest/InternalScope/Child");
	static constexpr const TCHAR* SiblingModulePath = TEXT("/verse.org/VerseSubobjectScopeContainmentTest/Sibling");
	static constexpr const TCHAR* PublicScopePath = TEXT("/verse.org/VerseSubobjectScopeContainmentTest/PublicScope");
	static constexpr const TCHAR* ScopedScopePath = TEXT("/verse.org/VerseSubobjectScopeContainmentTest/ScopedScope");
	static constexpr const TCHAR* OutsideModulePath = TEXT("/verse.org/VerseSubobjectScopeContainmentOutside");

	FVerseSubobjectScopeContainmentRegistryHelper()
	{
		FRegistryBuilder Builder(PackageName);
		Builder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(RootModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(InternalScopePath), .Parent = FStrongVersePath(RootModulePath), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(InternalScopeChildPath), .Parent = FStrongVersePath(InternalScopePath), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(SiblingModulePath), .Parent = FStrongVersePath(RootModulePath), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(PublicScopePath), .Parent = FStrongVersePath(RootModulePath), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ScopedScopePath), .Parent = FStrongVersePath(RootModulePath), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Scoped, .ReadScopeAccessPaths = { FStrongVersePath(SiblingModulePath) } });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		FVerseSubobjectAccessTestRegistryHelper::RegisterPackage(Builder);
	}

	~FVerseSubobjectScopeContainmentRegistryHelper()
	{
		FVerseSubobjectAccessTestRegistryHelper::UnregisterPackage(PackageName);
	}

	static bool IsAccessible(const TCHAR* ScopePath, const TCHAR* CallerPath)
	{
		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { ScopePath }));
		const bool bResult = RuntimeAccess.IsAccessibleBy(FStrongVersePath(CallerPath).ToWeak());
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[ScopeContainment] Scope='%ls' Caller='%ls' IsAccessibleBy=%ls", ScopePath, CallerPath, bResult ? TEXT("true") : TEXT("false"));
		return bResult;
	}

private:
	static inline const FName PackageName = FName(TEXT("VerseSubobjectScopeContainmentTestPackage"));
};

// Reference behaviour is the compiler's CScope::CanAccess for a field declared <scoped{X}> outside X: it's readable from X and everything under it.
// The access level of X itself doesn't matter, and neither do the modules X grants when it's scoped.
TEST_CASE("UE::CoreUObject::VerseSubobjectAccess::ScopeContainment", "[CoreUObject][Verse]")
{
	using FHelper = FVerseSubobjectScopeContainmentRegistryHelper;
	FHelper Helper;

	SECTION("A scope module is accessible from itself and its submodules")
	{
		CHECK(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::InternalScopePath));
		CHECK(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::InternalScopeChildPath));
		CHECK(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::PublicScopePath));
		CHECK(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::ScopedScopePath));
	}

	SECTION("An internal scope module denies the rest of its enclosing module")
	{
		CHECK_FALSE(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::SiblingModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::RootModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::OutsideModulePath));
	}

	SECTION("A public scope module denies callers outside it")
	{
		CHECK_FALSE(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::SiblingModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::RootModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::OutsideModulePath));
	}

	SECTION("A scoped scope module denies the modules it grants")
	{
		CHECK_FALSE(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::SiblingModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::RootModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::OutsideModulePath));
	}
}

// Registers a declaring class, its subclasses in the same and another module, an unrelated class and module functions, mirroring the paths Verse declarations produce.
class FVerseSubobjectDeclaringClassRegistryHelper
{
public:
	static constexpr const TCHAR* ModulePath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest");
	static constexpr const TCHAR* ClassPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/owner_class");
	static constexpr const TCHAR* ClassMethodPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/owner_class/Method");
	static constexpr const TCHAR* SubclassPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/sub_class");
	static constexpr const TCHAR* SubclassMethodPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/sub_class/Method");
	static constexpr const TCHAR* OtherClassPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/other_class");
	static constexpr const TCHAR* OtherClassMethodPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/other_class/Method");
	static constexpr const TCHAR* ModuleFunctionPath = TEXT("/verse.org/VerseSubobjectDeclaringClassTest/module_function");
	static constexpr const TCHAR* GrantedModulePath = TEXT("/verse.org/VerseSubobjectDeclaringClassGranted");
	static constexpr const TCHAR* GrantedFunctionPath = TEXT("/verse.org/VerseSubobjectDeclaringClassGranted/granted_function");
	static constexpr const TCHAR* OutsideModulePath = TEXT("/verse.org/VerseSubobjectDeclaringClassOutside");
	static constexpr const TCHAR* OutsideSubclassPath = TEXT("/verse.org/VerseSubobjectDeclaringClassOutside/outside_sub_class");
	static constexpr const TCHAR* OutsideSubclassMethodPath = TEXT("/verse.org/VerseSubobjectDeclaringClassOutside/outside_sub_class/Method");
	static constexpr const TCHAR* OutsideFunctionPath = TEXT("/verse.org/VerseSubobjectDeclaringClassOutside/outside_function");

	FVerseSubobjectDeclaringClassRegistryHelper()
	{
		FRegistryBuilder Builder(PackageName);
		Builder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ClassPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ClassMethodPath), .Parent = FStrongVersePath(ClassPath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(SubclassPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public, .ClassSuper = FStrongVersePath(ClassPath) });
		Builder.RegisterPath({ .Path = FStrongVersePath(SubclassMethodPath), .Parent = FStrongVersePath(SubclassPath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OtherClassPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OtherClassMethodPath), .Parent = FStrongVersePath(OtherClassPath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ModuleFunctionPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(GrantedModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(GrantedFunctionPath), .Parent = FStrongVersePath(GrantedModulePath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideSubclassPath), .Parent = FStrongVersePath(OutsideModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public, .ClassSuper = FStrongVersePath(ClassPath) });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideSubclassMethodPath), .Parent = FStrongVersePath(OutsideSubclassPath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideFunctionPath), .Parent = FStrongVersePath(OutsideModulePath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		FVerseSubobjectAccessTestRegistryHelper::RegisterPackage(Builder);
	}

	~FVerseSubobjectDeclaringClassRegistryHelper()
	{
		FVerseSubobjectAccessTestRegistryHelper::UnregisterPackage(PackageName);
	}

	// Builds the runtime access of a field declared in owner_class, the way a promoted subobject gets it.
	static bool IsAccessible(EVerseAccessLevel AccessLevel, TArray<FString> AuthoredScopes, const TCHAR* CallerPath)
	{
		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(FVerseAccessSpecifier(AccessLevel, MoveTemp(AuthoredScopes)), ClassPath);
		const bool bResult = RuntimeAccess.IsAccessibleBy(FStrongVersePath(CallerPath).ToWeak());
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[DeclaringClassScope] Level=%d Caller='%ls' IsAccessibleBy=%ls", static_cast<int32>(AccessLevel), CallerPath, bResult ? TEXT("true") : TEXT("false"));
		return bResult;
	}

private:
	static inline const FName PackageName = FName(TEXT("VerseSubobjectDeclaringClassTestPackage"));
};

// Reference behaviour is the compiler's CScope::CanAccess for a field of owner_class declared with the same specifier, read from each caller.
TEST_CASE("UE::CoreUObject::VerseSubobjectAccess::DeclaringClassScope", "[CoreUObject][Verse]")
{
	using FHelper = FVerseSubobjectDeclaringClassRegistryHelper;
	FHelper Helper;

	SECTION("An internal field is accessible from the module of its declaring class")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Internal, {}, FHelper::ClassMethodPath));
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Internal, {}, FHelper::ModuleFunctionPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Internal, {}, FHelper::GrantedFunctionPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Internal, {}, FHelper::OutsideSubclassMethodPath));
	}

	SECTION("A private field is accessible only from its declaring class")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Private, {}, FHelper::ClassMethodPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Private, {}, FHelper::SubclassMethodPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Private, {}, FHelper::OtherClassMethodPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Private, {}, FHelper::ModuleFunctionPath));
	}

	SECTION("A protected field is accessible from its declaring class and its subclasses")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Protected, {}, FHelper::ClassMethodPath));
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Protected, {}, FHelper::SubclassMethodPath));
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Protected, {}, FHelper::OutsideSubclassMethodPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Protected, {}, FHelper::OtherClassMethodPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Protected, {}, FHelper::ModuleFunctionPath));
	}

	SECTION("A scoped field is accessible from its scopes and the module of its declaring class")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Scoped, { FHelper::GrantedModulePath }, FHelper::GrantedFunctionPath));
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Scoped, { FHelper::GrantedModulePath }, FHelper::ModuleFunctionPath));
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Scoped, { FHelper::GrantedModulePath }, FHelper::OtherClassMethodPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Scoped, { FHelper::GrantedModulePath }, FHelper::OutsideFunctionPath));
	}

	SECTION("Rebuilding and checking inside a transaction commits")
	{
		if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
		{
			SUCCEED("The AutoRTFM runtime is disabled in this build, so the transactional path is not exercised.");
			return;
		}

		// Native default objects run this path inside a transaction.
		const FStrongVersePath CallerPath(FHelper::ModuleFunctionPath);
		FRuntimeVerseAccessSpecifier RuntimeAccess;
		bool bGranted = false;
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&RuntimeAccess, &bGranted, &CallerPath] {
			RuntimeAccess.Rebuild(FVerseAccessSpecifier(EVerseAccessLevel::Internal), FHelper::ClassPath);
			bGranted = RuntimeAccess.IsAccessibleBy(CallerPath.ToWeak());
		});
		CHECK(Result == AutoRTFM::ETransactionResult::Committed);
		CHECK(bGranted);
	}
}

TEST_CASE("UE::CoreUObject::VerseSubobjectAccess::IsDirectlyAccessible", "[CoreUObject][Verse]")
{
	UVerseSubobjectAccessTestObject* Subobject = NewObject<UVerseSubobjectAccessTestObject>();

	// The fixture outlives the test until a GC, and its runtime cache would keep scope paths alive for the VersePath leak checks that may run next.
	ON_SCOPE_EXIT
	{
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public));
		Subobject->MarkAsGarbage();
	};

	SECTION("Public is accessible to any caller the registry knows")
	{
		FVerseSubobjectAccessTestRegistryHelper Helper;
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public));
		const bool bResult = Subobject->IsDirectlyAccessible(Helper.DeniedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] Public: IsDirectlyAccessible(Denied)=%ls (expected true)", bResult ? TEXT("true") : TEXT("false"));
		CHECK(bResult);
	}

	SECTION("Public is denied to a caller without a Verse path")
	{
		// The invalid caller is the point of this test, so the registry's missing-context warning is expected and silenced.
		FLogScopedVerbosityOverride SuppressMissingCallerWarning(&LogVersePathRegistry, ELogVerbosity::Fatal);
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public));
		const bool bResult = Subobject->IsDirectlyAccessible(InvalidVersePathHandle);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] Public: IsDirectlyAccessible(Null)=%ls (expected false)", bResult ? TEXT("true") : TEXT("false"));
		CHECK_FALSE(bResult);
	}

	SECTION("EpicInternal respects force-visible test hook")
	{
		// The hook skips only the epic_internal check, so the caller still needs a path the registry knows.
		FVerseSubobjectAccessTestRegistryHelper Helper;
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
		SetForceEpicInternalVisible(true);
		const bool bResult = Subobject->IsDirectlyAccessible(Helper.DeniedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] EpicInternal+ForceVisible: IsDirectlyAccessible(Denied)=%ls (expected true)", bResult ? TEXT("true") : TEXT("false"));
		CHECK(bResult);
		SetForceEpicInternalVisible(false);
	}

	SECTION("EpicInternal respects force-hidden test hook")
	{
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
		SetForceEpicInternalHidden(true);
		const bool bResult = Subobject->IsDirectlyAccessible(InvalidVersePathHandle);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] EpicInternal+ForceHidden: IsDirectlyAccessible(Null)=%ls (expected false)", bResult ? TEXT("true") : TEXT("false"));
		CHECK_FALSE(bResult);
		SetForceEpicInternalHidden(false);
	}

	SECTION("EpicInternal denies access when there is no active Verse caller")
	{
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
		const bool bResult = Subobject->IsDirectlyAccessible(InvalidVersePathHandle);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] EpicInternal+NoForce+NoVerseCaller: IsDirectlyAccessible(Null)=%ls (expected false)", bResult ? TEXT("true") : TEXT("false"));
		CHECK_FALSE(bResult);
	}

	SECTION("Internal/Private/Protected/Scoped resolve through the runtime registry cache")
	{
		FVerseSubobjectAccessTestRegistryHelper Helper;

		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { FVerseSubobjectAccessTestRegistryHelper::GrantedModulePath }));
		const bool bGrantedResult = Subobject->IsDirectlyAccessible(Helper.GrantedCallerPath);
		const bool bDeniedResult = Subobject->IsDirectlyAccessible(Helper.DeniedCallerPath);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] Scoped(Granted): GrantedCaller=%ls (expected true), DeniedCaller=%ls (expected false)",
			bGrantedResult ? TEXT("true") : TEXT("false"), bDeniedResult ? TEXT("true") : TEXT("false"));
		CHECK(bGrantedResult);
		CHECK_FALSE(bDeniedResult);
	}
}

// Registers classes whose enclosure is or isn't readable from outside their module, mirroring the paths Verse declarations produce.
class FVerseSubobjectEnclosureRegistryHelper
{
public:
	static constexpr const TCHAR* ModulePath = TEXT("/verse.org/VerseSubobjectEnclosureTest");
	static constexpr const TCHAR* InternalClassPath = TEXT("/verse.org/VerseSubobjectEnclosureTest/internal_class");
	static constexpr const TCHAR* PublicClassPath = TEXT("/verse.org/VerseSubobjectEnclosureTest/public_class");
	static constexpr const TCHAR* HiddenModulePath = TEXT("/verse.org/VerseSubobjectEnclosureTest/Hidden");
	static constexpr const TCHAR* HiddenPublicClassPath = TEXT("/verse.org/VerseSubobjectEnclosureTest/Hidden/hidden_public_class");
	static constexpr const TCHAR* ModuleFunctionPath = TEXT("/verse.org/VerseSubobjectEnclosureTest/module_function");
	static constexpr const TCHAR* OutsideModulePath = TEXT("/verse.org/VerseSubobjectEnclosureOutside");
	static constexpr const TCHAR* OutsideFunctionPath = TEXT("/verse.org/VerseSubobjectEnclosureOutside/outside_function");

	FVerseSubobjectEnclosureRegistryHelper()
	{
		FRegistryBuilder Builder(PackageName);
		Builder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(InternalClassPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(PublicClassPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(HiddenModulePath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
		Builder.RegisterPath({ .Path = FStrongVersePath(HiddenPublicClassPath), .Parent = FStrongVersePath(HiddenModulePath), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(ModuleFunctionPath), .Parent = FStrongVersePath(ModulePath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		Builder.RegisterPath({ .Path = FStrongVersePath(OutsideFunctionPath), .Parent = FStrongVersePath(OutsideModulePath), .Kind = EPathKind::Function, .ReadAccess = EVerseAccessLevel::Public });
		FVerseSubobjectAccessTestRegistryHelper::RegisterPackage(Builder);
	}

	~FVerseSubobjectEnclosureRegistryHelper()
	{
		FVerseSubobjectAccessTestRegistryHelper::UnregisterPackage(PackageName);
	}

	// Builds the runtime access of a field declared in DeclaringClassPath, the way a promoted subobject gets it, and reads it the way IsDirectlyAccessible does.
	static bool IsAccessible(EVerseAccessLevel AccessLevel, TArray<FString> AuthoredScopes, const TCHAR* DeclaringClassPath, const TCHAR* CallerPath)
	{
		FRuntimeVerseAccessSpecifier RuntimeAccess;
		RuntimeAccess.Rebuild(FVerseAccessSpecifier(AccessLevel, MoveTemp(AuthoredScopes)), DeclaringClassPath);
		const FWeakVersePath Caller = FStrongVersePath(CallerPath).ToWeak();
		const bool bResult = AccessLevel == EVerseAccessLevel::Public ? RuntimeAccess.IsDeclaringClassAccessibleBy(Caller) : RuntimeAccess.IsAccessibleBy(Caller);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[DeclaringClassEnclosure] Level=%d Class='%ls' Caller='%ls' Accessible=%ls", static_cast<int32>(AccessLevel), DeclaringClassPath, CallerPath, bResult ? TEXT("true") : TEXT("false"));
		return bResult;
	}

private:
	static inline const FName PackageName = FName(TEXT("VerseSubobjectEnclosureTestPackage"));
};

// Reference behaviour is the compiler's CScope::CanAccess, which also requires the class declaring a field to be readable from the caller.
TEST_CASE("UE::CoreUObject::VerseSubobjectAccess::DeclaringClassEnclosure", "[CoreUObject][Verse]")
{
	using FHelper = FVerseSubobjectEnclosureRegistryHelper;
	FHelper Helper;

	SECTION("A public field of an internal class is denied outside the class's module")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Public, {}, FHelper::InternalClassPath, FHelper::ModuleFunctionPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Public, {}, FHelper::InternalClassPath, FHelper::OutsideFunctionPath));
	}

	SECTION("A public field of a public class in an internal module is denied outside the module's parent")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Public, {}, FHelper::HiddenPublicClassPath, FHelper::ModuleFunctionPath));
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Public, {}, FHelper::HiddenPublicClassPath, FHelper::OutsideFunctionPath));
	}

	SECTION("A public field of a public class is accessible from anywhere")
	{
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Public, {}, FHelper::PublicClassPath, FHelper::OutsideFunctionPath));
	}

	SECTION("A public field of a declaring class the registry doesn't know is denied")
	{
		// Every class registers with its package, so an unknown one is stale data. The registry's missing-class warning is expected and silenced.
		FLogScopedVerbosityOverride SuppressMissingClassWarning(&LogVersePathRegistry, ELogVerbosity::Fatal);
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Public, {}, TEXT("/verse.org/VerseSubobjectEnclosureTest/unregistered_class"), FHelper::ModuleFunctionPath));
	}

	SECTION("A scoped field is denied to its scope when the declaring class isn't readable there")
	{
		CHECK_FALSE(FHelper::IsAccessible(EVerseAccessLevel::Scoped, { FHelper::OutsideModulePath }, FHelper::InternalClassPath, FHelper::OutsideFunctionPath));
		CHECK(FHelper::IsAccessible(EVerseAccessLevel::Scoped, { FHelper::OutsideModulePath }, FHelper::PublicClassPath, FHelper::OutsideFunctionPath));
	}

	SECTION("A subobject keeps its declaring class through an access edit and checks it for every level")
	{
		UVerseSubobjectAccessTestObject* Subobject = NewObject<UVerseSubobjectAccessTestObject>();
		ON_SCOPE_EXIT
		{
			// Drops the cached paths so they don't outlive the test until a GC.
			SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public), InvalidVersePathHandle);
			Subobject->MarkAsGarbage();
		};
		const FWeakVersePath ModuleCaller = FStrongVersePath(FHelper::ModuleFunctionPath).ToWeak();
		const FWeakVersePath OutsideCaller = FStrongVersePath(FHelper::OutsideFunctionPath).ToWeak();

		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public), FStrongVersePath(FHelper::InternalClassPath).ToWeak());
		CHECK(Subobject->IsDirectlyAccessible(ModuleCaller));
		CHECK_FALSE(Subobject->IsDirectlyAccessible(OutsideCaller));
		{
			// A caller without a Verse path is denied, so the registry's missing-context warning is expected and silenced.
			FLogScopedVerbosityOverride SuppressMissingCallerWarning(&LogVersePathRegistry, ELogVerbosity::Fatal);
			CHECK_FALSE(Subobject->IsDirectlyAccessible(InvalidVersePathHandle));
		}

		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { FHelper::OutsideModulePath, FHelper::ModulePath }));
		CHECK(Subobject->IsDirectlyAccessible(ModuleCaller));
		CHECK_FALSE(Subobject->IsDirectlyAccessible(OutsideCaller));

		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
		SetForceEpicInternalVisible(true);
		ON_SCOPE_EXIT
		{
			SetForceEpicInternalVisible(false);
		};
		CHECK(Subobject->IsDirectlyAccessible(ModuleCaller));
		CHECK_FALSE(Subobject->IsDirectlyAccessible(OutsideCaller));
	}
}

#endif // WITH_LOW_LEVEL_TESTS
#endif // WITH_TESTS
