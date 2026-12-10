// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	Subobject->RuntimeVerseAccess.Rebuild(InSpec, Subobject->DeclaringClassVersePath);
}

void SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*> Subobject, const FVerseAccessSpecifier& InSpec, const UE::Core::FWeakVersePath& DeclaringClassPath)
{
	Subobject->VerseAccessibility = InSpec;
	Subobject->DeclaringClassVersePath = DeclaringClassPath.IsValidHandle() ? FString(*DeclaringClassPath.ToString()) : FString();
	Subobject->RuntimeVerseAccess.Rebuild(InSpec, Subobject->DeclaringClassVersePath);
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
	// Only scope-based levels reach this check, which only the declaring class and the scopes grant, so with neither the field fails closed.
	if (ScopePaths.IsEmpty() && !DeclaringClassPath.IsValidHandle())
	{
		return false;
	}

	// A dynamic field has no Verse path of its own, so the registry checks the caller against the specifier as if it were a static field declared with it.
	// An invalid caller path is denied by the registry on purpose, so a caller without path data cannot jailbreak the specifier.
	return UE::VersePathRegistry::FVersePathRegistry::Get().CanAccessDynamicField(CallerPath, DeclaringClassPath.ToWeak(), AccessLevel, ScopePaths);
}

bool FRuntimeVerseAccessSpecifier::IsDeclaringClassAccessibleBy(const UE::Core::FWeakVersePath& CallerPath) const
{
	// The field's own level already granted, so only its declaring class is left, which is all the registry checks for a public field.
	// The registry is asked even without a declaring class, since it also denies a caller it doesn't know, such as one whose path was lost.
	return UE::VersePathRegistry::FVersePathRegistry::Get().CanAccessDynamicField(CallerPath, DeclaringClassPath.ToWeak(), EVerseAccessLevel::Public, {});
}

void FRuntimeVerseAccessSpecifier::Rebuild(const FVerseAccessSpecifier& Specifier, FStringView InDeclaringClassPath)
{
	// Runs in the closed, so an abort rolls the cache back with the specifier. Verse paths are safe to create and release in a transaction.
	AccessLevel = Specifier.GetAccess().Get(EVerseAccessLevel::Public);
	DeclaringClassPath = InDeclaringClassPath.IsEmpty() ? UE::Core::FStrongVersePath() : UE::Core::FStrongVersePath{FWideStringView(InDeclaringClassPath)};
	if (!InDeclaringClassPath.IsEmpty() && !DeclaringClassPath.IsValidHandle())
	{
		UE_LOGF(LogVerseSubobjectAccess, Error, "Declaring class '%ls' is not a valid Verse path and will be ignored.", *FString(InDeclaringClassPath));
	}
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

	// Internal, Private, Protected and Scoped convey access through the declaring class and the scope paths, so with neither the field denies every caller.
	if (ScopePaths.IsEmpty() && !DeclaringClassPath.IsValidHandle() && AccessLevel != EVerseAccessLevel::Public && AccessLevel != EVerseAccessLevel::EpicInternal)
	{
		UE_LOGF(LogVerseSubobjectAccess, Warning, "Access level %d has no valid access scope or declaring class, so the field denies all callers.", static_cast<int32>(AccessLevel));
	}
}

bool UBaseVerseSubobject::IsDirectlyAccessible(const UE::Core::FWeakVersePath& CallerPath) const
{
	SCOPE_CYCLE_COUNTER(STAT_RuntimeAccessSpecifier);

	const EVerseAccessLevel AccessLevel = VerseAccessibility.Kind.Get(EVerseAccessLevel::Public);

	if (AccessLevel == EVerseAccessLevel::Public)
	{
		return RuntimeVerseAccess.IsDeclaringClassAccessibleBy(CallerPath);
	}
	else if (AccessLevel == EVerseAccessLevel::EpicInternal)
	{
		if (UE::AccessSpecifier::CVarForceEpicInternalHidden.GetValueOnAnyThread())
		{
			return false;
		}

		if (!UE::AccessSpecifier::CVarForceEpicInternalVisibile.GetValueOnAnyThread() && !::Verse::VerseVM::CanCallerAccessEpicInternal())
		{
			return false;
		}

		return RuntimeVerseAccess.IsDeclaringClassAccessibleBy(CallerPath);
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
	RuntimeVerseAccess.Rebuild(VerseAccessibility, DeclaringClassVersePath);
}

void UBaseVerseSubobject::PostReinitProperties()
{
	Super::PostReinitProperties();
	// Subobject instancing copies VerseAccessibility from the archetype after PostInitProperties, so the cache has to follow it.
	RuntimeVerseAccess.Rebuild(VerseAccessibility, DeclaringClassVersePath);
}

void UBaseVerseSubobject::PostLoad()
{
	Super::PostLoad();
	RuntimeVerseAccess.Rebuild(VerseAccessibility, DeclaringClassVersePath);
}

void UBaseVerseSubobject::PostDuplicate(EDuplicateMode::Type DuplicateMode)
{
	Super::PostDuplicate(DuplicateMode);
	// We have to rebuild this on duplicate because Verse path data types are not UPROPERTY-able.
	RuntimeVerseAccess.Rebuild(VerseAccessibility, DeclaringClassVersePath);
}

#if WITH_EDITOR
void UBaseVerseSubobject::PostEditUndo()
{
	Super::PostEditUndo();
	// Undo restores VerseAccessibility without going through SetOwningFieldAccessSpecifier.
	RuntimeVerseAccess.Rebuild(VerseAccessibility, DeclaringClassVersePath);
}

void UBaseVerseSubobject::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	// A details panel edit writes VerseAccessibility directly, so the cache has to follow it.
	RuntimeVerseAccess.Rebuild(VerseAccessibility, DeclaringClassVersePath);
}
#endif
