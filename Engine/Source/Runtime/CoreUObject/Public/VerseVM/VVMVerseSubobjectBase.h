// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"
#include "Misc/VersePath.h"
#include "UObject/Object.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#include "VVMVerseSubobjectBase.generated.h"

DECLARE_STATS_GROUP_VERBOSE(TEXT("Verse VM Subobject"), STATGROUP_VVMSubobject, STATCAT_Advanced);
COREUOBJECT_API DECLARE_LOG_CATEGORY_EXTERN(LogVerseSubobjectAccess, Log, All);

class UBaseVerseSubobject;

namespace UE::AccessSpecifier
{

/**
 * Returns the Verse access specifier declared on the field that owns this subobject.
 * The specifier is relative to the owning class — see UBaseVerseSubobject class comment.
 */
COREUOBJECT_API FVerseAccessSpecifier GetOwningFieldAccessSpecifier(TNotNull<const UBaseVerseSubobject*> Subobject);

/** Sets the Verse access specifier on this subobject. Plain write for initialization paths; a
 *  user edit that must persist under overridable serialization uses
 *  UE::SceneGraphAPI::EditOwningFieldAccessSpecifier instead. */
COREUOBJECT_API void SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*> Subobject, const FVerseAccessSpecifier& InSpec);

/**
 * Returns the specifier with the scope its access level implies from the declaring class when none was authored.
 * Internal implies the module enclosing the class, Private and Protected imply the class itself.
 * Public, EpicInternal, Scoped, authored scopes and an invalid class path are returned unchanged.
 */
COREUOBJECT_API FVerseAccessSpecifier ResolveImpliedAccessScope(const FVerseAccessSpecifier& InSpec, const UE::Core::FWeakVersePath& DeclaringClassPath);

/**
 * Returns the Verse path of the Verse code that called into the currently-executing native function.
 */
COREUOBJECT_API UE::Core::FWeakVersePath GetCallerVersePath();

/**
 * Sets the state of CVarForceEpicInternalHidden to bForceHidden.
 * Used for testing entity/component field access.
 */
COREUOBJECT_API void SetForceEpicInternalHidden(bool bForceHidden);

/**
 * Sets the state of CVarForceEpicInternalVisibile to bForceVisible.
 * Used for testing entity/component field access. Takes effect only when CVarForceEpicInternalHidden is false.
 */
COREUOBJECT_API void SetForceEpicInternalVisible(bool bForceVisible);
} // namespace UE::AccessSpecifier

USTRUCT()
struct FRuntimeVerseAccessSpecifier
{
	GENERATED_BODY();

	FRuntimeVerseAccessSpecifier() {}

	bool IsAccessibleBy(const UE::Core::FWeakVersePath& CallerPath) const;

	/** Rebuilds the cached scope paths from the editor-authored access scopes; a scope-based level with no valid scope denies every caller. */
	COREUOBJECT_API void Rebuild(const FVerseAccessSpecifier& Specifier);

protected:
	// Strong paths keep the path records alive so a cached scope can never go stale or be reused by a different path.
	TArray<UE::Core::FStrongVersePath> ScopePaths{};
};

/**
 * Base class for UObject subobjects owned by a Verse class (entities, components).
 * Carries the Verse-level accessibility declared on the owning field, not the object itself —
 * conceptually this is the access specifier of the field on the parent that points here.
 * Default is Public for backward compatibility with all existing subobjects.
 * This class is intended to be temporary until access data is stored directly on the owning field.
 */
UCLASS(MinimalAPI, Abstract)
class UBaseVerseSubobject : public UObject
{
	GENERATED_BODY()

	//~ Begin UObject interface
public:
	COREUOBJECT_API virtual void PostInitProperties() override;
	COREUOBJECT_API virtual void PostReinitProperties() override;
	COREUOBJECT_API virtual void PostLoad() override;
	COREUOBJECT_API virtual void PostDuplicate(EDuplicateMode::Type DuplicateMode) override;
#if WITH_EDITOR
	COREUOBJECT_API virtual void PostEditUndo() override;
	COREUOBJECT_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject interface

public:
	/**
	 * Returns true if the caller at the provided Verse path may read the dynamic field that owns this subobject.
	 * This only evaluates the owning field's own access specifier, as if it were a static field declared with that specifier.
	 * Public is always visible, EpicInternal requires a native or epic_internal caller, and scoped levels require the caller to be inside a listed scope.
	 * It does not check the accessibility of the field's declared type, the value's concrete type, or the path by which the caller reached this entity.
	 * Those checks remain the compiler's job for static types and the Verse path registry's job for registered paths.
	 */
	COREUOBJECT_API bool IsDirectlyAccessible(const UE::Core::FWeakVersePath& CallerPath) const;

private:
	// Editor-specified data regarding Verse accessibility.
	UPROPERTY()
	FVerseAccessSpecifier VerseAccessibility;

	FRuntimeVerseAccessSpecifier RuntimeVerseAccess;

	friend FVerseAccessSpecifier UE::AccessSpecifier::GetOwningFieldAccessSpecifier(TNotNull<const UBaseVerseSubobject*>);
	friend void UE::AccessSpecifier::SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*>, const FVerseAccessSpecifier&);
};
