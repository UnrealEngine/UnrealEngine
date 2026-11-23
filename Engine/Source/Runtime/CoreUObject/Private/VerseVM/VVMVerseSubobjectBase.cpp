// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerseSubobjectBase.h"

#include "AutoRTFM/Defines.h"
#include "HAL/IConsoleManager.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMVerse.h"

DECLARE_CYCLE_STAT(TEXT("Runtime Access Specifier"), STAT_RuntimeAccessSpecifier, STATGROUP_VVMSubobject);
DEFINE_LOG_CATEGORY(LogVerseSubobjectAccess);

namespace UE::AccessSpecifier
{
static TAutoConsoleVariable<bool> CVarForceEpicInternalHidden(TEXT("Entity.ForceEpicInternalHidden"), false, TEXT("If true, always treat epic_internal entity/components fields as hidden."));
static TAutoConsoleVariable<bool> CVarForceEpicInternalVisibile(TEXT("Entity.ForceEpicInternalVisible"), false, TEXT("If true, always treat epic_internal entity/components fields as visible, bypassing native-caller detection. Ignored if CVarForceEpicInternalHidden is true."));

FVerseAccessSpecifier GetOwningFieldAccessSpecifier(TNotNull<const UBaseVerseSubobject*> Subobject)
{
	return Subobject->VerseAccessibility;
}

void SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*> Subobject, const FVerseAccessSpecifier& InSpec)
{
	Subobject->VerseAccessibility = InSpec;
	Subobject->RuntimeVerseAccess.Rebuild(InSpec);
}

FVerseAccessSpecifier ResolveImpliedAccessScope(const FVerseAccessSpecifier& InSpec, const UE::Core::FWeakVersePath& DeclaringClassPath)
{
	const EVerseAccessLevel AccessLevel = InSpec.GetAccess().Get(EVerseAccessLevel::Public);
	const bool bImpliesClassScope = AccessLevel == EVerseAccessLevel::Private || AccessLevel == EVerseAccessLevel::Protected;
	const bool bImpliesModuleScope = AccessLevel == EVerseAccessLevel::Internal;
	if ((!bImpliesClassScope && !bImpliesModuleScope) || !InSpec.GetAccessScopes().IsEmpty() || !DeclaringClassPath.IsValidHandle())
	{
		return InSpec;
	}

	// Native default objects are built inside a transaction, and the path table guards itself with a plain FRWLock that AutoRTFM cannot run closed.
	// These are reads with nothing to roll back, so they run in the open.
	FString ScopeString;
	UE_AUTORTFM_OPEN
	{
		UE::Core::FWeakVersePath ScopePath = DeclaringClassPath;
		if (bImpliesModuleScope)
		{
			// Nested classes sit below their outer class, so walk up until a path the registry knows as a module.
			// A parent without registry data ends the walk there, since an unregistered top-level class still has its module as its lexical parent.
			// On a first compile the package is registered only after its CDOs are built, so a nested class would stop at its outer class here.
			// Field attributes are limited to native classes, which are declared at module scope, so that case has no producer today.
			const UE::VersePathRegistry::FVersePathRegistry& Registry = UE::VersePathRegistry::FVersePathRegistry::Get();
			UE::VersePathRegistry::FPathData PathData;
			ScopePath = ScopePath.GetParent();
			while (ScopePath.IsValidHandle() && Registry.TryGetPathData(ScopePath, PathData) && PathData.Kind != UE::VersePathRegistry::EPathKind::Module)
			{
				ScopePath = ScopePath.GetParent();
			}
		}

		if (ScopePath.IsValidHandle())
		{
			ScopeString = FString(*ScopePath.ToString());
		}
	};

	if (ScopeString.IsEmpty())
	{
		return InSpec;
	}

	return FVerseAccessSpecifier(AccessLevel, {MoveTemp(ScopeString)});
}

UE::Core::FWeakVersePath GetCallerVersePath()
{
	return ::Verse::VerseVM::GetCallerVersePath();
}

void SetForceEpicInternalHidden(bool bForceHidden)
{
	bool bOriginalValue = CVarForceEpicInternalHidden.GetValueOnAnyThread();

	UE_AUTORTFM_OPEN
	{
		CVarForceEpicInternalHidden->Set(bForceHidden);
	};

	AutoRTFM::OnAbort([bCapturedOriginalValue = bOriginalValue] {
		CVarForceEpicInternalHidden->Set(bCapturedOriginalValue);
	});
}

void SetForceEpicInternalVisible(bool bForceVisible)
{
	bool bOriginalValue = CVarForceEpicInternalVisibile.GetValueOnAnyThread();

	UE_AUTORTFM_OPEN
	{
		CVarForceEpicInternalVisibile->Set(bForceVisible);
	};

	AutoRTFM::OnAbort([bCapturedOriginalValue = bOriginalValue] {
		CVarForceEpicInternalVisibile->Set(bCapturedOriginalValue);
	});
}
} // namespace UE::AccessSpecifier

bool FRuntimeVerseAccessSpecifier::IsAccessibleBy(const UE::Core::FWeakVersePath& CallerPath) const
{
	// Only scope-based levels reach this check, so no scope means nothing grants access and the field fails closed.
	if (ScopePaths.Num() == 0)
	{
		return false;
	}

	// A dynamic field has no Verse path of its own, so it cannot be registered and queried like a static <scoped{...}> field.
	// The intended rule is static scoped semantics: the caller is granted if its module is the scope module or one of its submodules.
	// CanRead(Caller, Scope) instead answers whether the caller may read the scope module, which depends on that module's own access level.
	// For an Internal scope module the two questions coincide, which is why the tests register their scope modules as Internal.
	// For a Public scope module CanRead grants every caller, and for a Scoped one it also grants that module's own grantees.
	// The registry has no public containment query yet; a batch API planned on the registry side will replace this call.
	// An invalid caller path is denied by CanRead on purpose, so a caller without path data cannot jailbreak the specifier.
	const UE::VersePathRegistry::FVersePathRegistry& Registry = UE::VersePathRegistry::FVersePathRegistry::Get();
	for (const UE::Core::FStrongVersePath& Scope : ScopePaths)
	{
		if (Registry.CanRead(CallerPath, Scope.ToWeak()))
		{
			return true;
		}
	}

	return false;
}

void FRuntimeVerseAccessSpecifier::Rebuild(const FVerseAccessSpecifier& Specifier)
{
	// Creating and releasing strong paths takes the path table's plain FRWLock, which AutoRTFM cannot run closed, so the cache is rebuilt in the open.
	// TODO(SOL-10656): An aborted transaction rolls back VerseAccessibility but not this cache; restore it with AutoRTFM::OnAbort or move FVersePathTable in Verse_Path.cpp to a transactionally safe lock.
	UE_AUTORTFM_OPEN
	{
		ScopePaths.Reset();
		for (const FString& ScopePath : Specifier.GetAccessScopes())
		{
			UE::Core::FStrongVersePath StrongPath{FWideStringView(*ScopePath)};
			if (StrongPath.IsValidHandle())
			{
				ScopePaths.Emplace(MoveTemp(StrongPath));
			}
			else
			{
				UE_LOGF(LogVerseSubobjectAccess, Error, "Access scope '%ls' is not a valid Verse path and will be ignored.", *ScopePath);
			}
		}
	};

	// Internal, Private, Protected and Scoped all convey access through their scope paths, so an empty cache denies every caller.
	const EVerseAccessLevel AccessLevel = Specifier.GetAccess().Get(EVerseAccessLevel::Public);
	if (ScopePaths.IsEmpty() && AccessLevel != EVerseAccessLevel::Public && AccessLevel != EVerseAccessLevel::EpicInternal)
	{
		UE_LOGF(LogVerseSubobjectAccess, Warning, "Access level %d has no valid access scope, so the field denies all callers.", static_cast<int32>(AccessLevel));
	}
}

bool UBaseVerseSubobject::IsDirectlyAccessible(const UE::Core::FWeakVersePath& CallerPath) const
{
	SCOPE_CYCLE_COUNTER(STAT_RuntimeAccessSpecifier);

	const EVerseAccessLevel AccessLevel = VerseAccessibility.Kind.Get(EVerseAccessLevel::Public);

	if (AccessLevel == EVerseAccessLevel::Public)
	{
		return true;
	}
	else if (AccessLevel == EVerseAccessLevel::EpicInternal)
	{
		if (UE::AccessSpecifier::CVarForceEpicInternalHidden.GetValueOnAnyThread())
		{
			return false;
		}

		if (UE::AccessSpecifier::CVarForceEpicInternalVisibile.GetValueOnAnyThread())
		{
			return true;
		}

		return ::Verse::VerseVM::CanCallerAccessEpicInternal();
	}
	// All other cases are either Internal, Private, Protected or Scoped, which rely on access scopes to convey access.
	else
	{
		return RuntimeVerseAccess.IsAccessibleBy(CallerPath);
	}
}

void UBaseVerseSubobject::PostInitProperties()
{
	Super::PostInitProperties();
	// We have to rebuild this on post init because Verse path data types are not UPROPERTY-able.
	RuntimeVerseAccess.Rebuild(VerseAccessibility);
}

void UBaseVerseSubobject::PostReinitProperties()
{
	Super::PostReinitProperties();
	// Subobject instancing copies VerseAccessibility from the archetype after PostInitProperties, so the cache has to follow it.
	RuntimeVerseAccess.Rebuild(VerseAccessibility);
}

void UBaseVerseSubobject::PostLoad()
{
	Super::PostLoad();
	RuntimeVerseAccess.Rebuild(VerseAccessibility);
}

void UBaseVerseSubobject::PostDuplicate(EDuplicateMode::Type DuplicateMode)
{
	Super::PostDuplicate(DuplicateMode);
	// We have to rebuild this on duplicate because Verse path data types are not UPROPERTY-able.
	RuntimeVerseAccess.Rebuild(VerseAccessibility);
}

#if WITH_EDITOR
void UBaseVerseSubobject::PostEditUndo()
{
	Super::PostEditUndo();
	// Undo restores VerseAccessibility without going through SetOwningFieldAccessSpecifier.
	RuntimeVerseAccess.Rebuild(VerseAccessibility);
}

void UBaseVerseSubobject::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	// A details panel edit writes VerseAccessibility directly, so the cache has to follow it.
	RuntimeVerseAccess.Rebuild(VerseAccessibility);
}
#endif
