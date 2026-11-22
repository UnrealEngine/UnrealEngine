// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseSubobjectAccessTest.h"

#if WITH_TESTS

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseSubobjectAccessTest)

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"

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

		// Scope modules must be Internal because IsAccessibleBy uses CanRead, which only matches scoped containment for Internal modules.
		// A Public scope module would make CanRead grant every caller and the Denied checks below would fail.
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

// Reference behaviour is the compiler's CScope::CanAccess: a subobject scoped to module X is accessible from wherever Verse code could reference a public member of X.
// An internal or scoped module is referenceable from its enclosing module and everything under it; scoped additionally grants its listed modules.
TEST_CASE("UE::CoreUObject::VerseSubobjectAccess::ScopeContainment", "[CoreUObject][Verse]")
{
	using FHelper = FVerseSubobjectScopeContainmentRegistryHelper;
	FHelper Helper;

	SECTION("Internal scope module is accessible from everything under its enclosing module")
	{
		CHECK(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::InternalScopePath));
		CHECK(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::InternalScopeChildPath));
		// TODO: Resolve SOL-10636 for these to report correctly; the registry anchors module targets one level too deep.
		// CHECK(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::SiblingModulePath));
		// CHECK(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::RootModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::InternalScopePath, FHelper::OutsideModulePath));
	}

	SECTION("Public scope module is accessible from everywhere")
	{
		CHECK(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::PublicScopePath));
		CHECK(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::SiblingModulePath));
		CHECK(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::RootModulePath));
		CHECK(FHelper::IsAccessible(FHelper::PublicScopePath, FHelper::OutsideModulePath));
	}

	SECTION("Scoped scope module is accessible from its enclosing module and the modules it lists")
	{
		CHECK(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::ScopedScopePath));
		CHECK(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::SiblingModulePath));
		// TODO: Resolve SOL-10636 for these to report correctly; the registry anchors module targets one level too deep.
		// CHECK(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::RootModulePath));
		CHECK_FALSE(FHelper::IsAccessible(FHelper::ScopedScopePath, FHelper::OutsideModulePath));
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

	SECTION("Public is always accessible")
	{
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::Public));
		const bool bResult = Subobject->IsDirectlyAccessible(InvalidVersePathHandle);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] Public: IsDirectlyAccessible(Null)=%ls (expected true)", bResult ? TEXT("true") : TEXT("false"));
		CHECK(bResult);
	}

	SECTION("EpicInternal respects force-visible test hook")
	{
		SetOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(EVerseAccessLevel::EpicInternal));
		SetForceEpicInternalVisible(true);
		const bool bResult = Subobject->IsDirectlyAccessible(InvalidVersePathHandle);
		UE_LOGF(LogVerseSubobjectAccessTest, Display, "[IsDirectlyAccessible] EpicInternal+ForceVisible: IsDirectlyAccessible(Null)=%ls (expected true)", bResult ? TEXT("true") : TEXT("false"));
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

#endif // WITH_LOW_LEVEL_TESTS
#endif // WITH_TESTS
