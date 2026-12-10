// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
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
 * Sets the Verse access specifier on this subobject along with the class that declares its owning field.
 * Like a static field, the field is then only accessible where that class is readable, whatever its access level, and the class
 * grants an Internal or Scoped field to its module and a Private or Protected one to itself, so InSpec needs no scope for that.
 * UE::Core::InvalidVersePathHandle clears the class, for a subobject that's no longer reached through a declared field,
 * such as a child added with its own access.
 * A default-constructed FWeakVersePath is the root path "/", not an invalid handle, so it doesn't clear it.
 * The overload without a class keeps the one already set, so an edit of the access level doesn't drop it.
 */
COREUOBJECT_API void SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*> Subobject, const FVerseAccessSpecifier& InSpec, const UE::Core::FWeakVersePath& DeclaringClassPath);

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

	/** Returns true if code at CallerPath could read a static field declared in the cached declaring class with the cached access level and scopes. */
	bool IsAccessibleBy(const UE::Core::FWeakVersePath& CallerPath) const;

	/**
	 * Returns true if code at CallerPath could read the cached declaring class, which a field of any access level needs.
	 * A field without a declaring class has nothing enclosing it, so it's granted to any caller the registry knows.
	 * A declaring class the registry doesn't know is denied, since every class registers with its package.
	 * A caller the registry doesn't know is denied, including one without a Verse path, such as a native caller or a task
	 * BPVM can't trace back to its Verse caller after a resume.
	 */
	bool IsDeclaringClassAccessibleBy(const UE::Core::FWeakVersePath& CallerPath) const;

	/**
	 * Rebuilds the cached access level, scope paths and declaring class from the editor-authored specifier and the class that declares the field.
	 * A scope-based level with neither a valid scope nor a declaring class denies every caller. An empty declaring class leaves the field unenclosed.
	 */
	COREUOBJECT_API void Rebuild(const FVerseAccessSpecifier& Specifier, FStringView InDeclaringClassPath = {});

protected:
	// Strong paths keep the path records alive so a cached scope can never go stale or be reused by a different path.
	TArray<UE::Core::FStrongVersePath> ScopePaths{};
	UE::Core::FStrongVersePath DeclaringClassPath{};
	EVerseAccessLevel AccessLevel = EVerseAccessLevel::Public;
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
	 * This evaluates the owning field's access specifier as if it were a static field declared with that specifier in its declaring class.
	 * Every level denies a caller the Verse path registry doesn't know, including one without a Verse path, and needs the
	 * declaring class, when one is set, to be registered and readable from the caller.
	 * Public needs nothing more, EpicInternal also requires an epic_internal caller, and the Verse path registry
	 * checks the scope-based levels the way the compiler checks a reference to a field declared with them.
	 * It does not check the accessibility of the field's declared type, the value's concrete type, or the path by which the caller reached this entity.
	 * Those checks remain the compiler's job for static types and the Verse path registry's job for registered paths.
	 */
	COREUOBJECT_API bool IsDirectlyAccessible(const UE::Core::FWeakVersePath& CallerPath) const;

private:
	// Editor-specified data regarding Verse accessibility.
	UPROPERTY()
	FVerseAccessSpecifier VerseAccessibility;

	// Verse path of the class that declares the owning field. Empty when the subobject isn't a declared field, such as a child added at runtime.
	// Verse path types aren't UPROPERTY-able, so the path is kept as a string and cached as a path by the runtime specifier.
	UPROPERTY()
	FString DeclaringClassVersePath;

	FRuntimeVerseAccessSpecifier RuntimeVerseAccess;

	friend FVerseAccessSpecifier UE::AccessSpecifier::GetOwningFieldAccessSpecifier(TNotNull<const UBaseVerseSubobject*>);
	friend void UE::AccessSpecifier::SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*>, const FVerseAccessSpecifier&);
	friend void UE::AccessSpecifier::SetOwningFieldAccessSpecifier(TNotNull<UBaseVerseSubobject*>, const FVerseAccessSpecifier&, const UE::Core::FWeakVersePath&);
};
