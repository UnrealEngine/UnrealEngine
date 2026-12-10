// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidgetVariantTypes.h"
#include "CoreMinimal.h"
#include "Templates/SubclassOf.h"
#include "UObject/Interface.h"

#include "UserWidgetVariantResolver.generated.h"

class UUserWidget;

UINTERFACE(MinimalAPI, Blueprintable, BlueprintType)
class UUserWidgetVariantResolver : public UInterface
{
	GENERATED_BODY()
};

/**
 * Opt-in interface implemented by a base widget class that wants to be substituted at instantiation
 * time for a subclass or an in-place sibling. The sole selection mechanism in the variant subsystem.
 *
 * Implement either in C++ (override ResolveVariantClass_Implementation) or in Blueprint
 * (override the BlueprintNativeEvent).
 *
 * Variants do NOT implement this interface. Only the base does. A variant is just an ordinary
 * UUserWidget subclass that is a subclass of the base or a sibling sharing its immediate super
 * (which must not be UUserWidget). Variants don't know they're being substituted in for someone
 * else; nothing about a variant changes by virtue of being a variant.
 *
 * Cooker visibility:
 *   Variants whose only reference is inside ResolveVariantClass are invisible to the asset
 *   reference graph and risk being pruned by the cooker. Declare cooker-visible variants via
 *   the UCLASS metadata hint:
 *
 *       UCLASS(meta=(VariantClasses="/Game/UI/Variants/WBP_X_Mobile.WBP_X_Mobile_C,/Game/UI/Variants/WBP_X_Desktop.WBP_X_Desktop_C"))
 *
 *   The metadata key UMG_VARIANT_CLASSES_META below is the canonical name. Game-side cook
 *   infrastructure (or a future engine change) can read this metadata to register the listed
 *   classes as hard references for cook purposes. UMGEditor validators warn at runtime if a
 *   resolver call observed during PIE returns a class not in the declared set.
 */
class IUserWidgetVariantResolver
{
	GENERATED_BODY()

public:
	/**
	 * Called on the CDO of the requested class before a widget instance exists. Read class
	 * defaults (via Self) and Context to choose a class to substitute. Return nullptr to
	 * use the requested class as-is.
	 *
	 * PURITY CONTRACT: must be a deterministic, side-effect-free function of
	 *   (CDO defaults, Context). Reading other subsystems is permitted if those reads are
	 *   themselves deterministic in this call's context. Mutating any state is undefined
	 *   behavior. Non-determinism causes silent footguns because the variant subsystem
	 *   caches the first result.
	 *
	 * The returned class MUST be able to replace the requested class in place: either a subclass
	 * of the requested class, or a sibling that shares its immediate base (IsChildOf the requested
	 * class's immediate super). UUserWidget is not a valid contract base. Anything else is discarded
	 * and a warning is logged.
	 *
	 * @param Context Caller-supplied context: typed payload, outer widget.
	 * @return The class to substitute (subclass or in-place sibling), or nullptr to keep the requested class.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "Variants")
	TSubclassOf<UUserWidget> ResolveVariantClass(const FUserWidgetVariantContext& Context) const;
	virtual TSubclassOf<UUserWidget> ResolveVariantClass_Implementation(const FUserWidgetVariantContext& Context) const
	{
		return nullptr;
	}
};

/**
 * Canonical UCLASS metadata key for declaring the variants a resolver implementation may return.
 * Used by cook tooling and the UMGEditor variant validators. The value is a comma-separated list
 * of fully-qualified class paths, for example:
 *   meta=(VariantClasses="/Game/UI/Variants/WBP_X_Mobile.WBP_X_Mobile_C,/Game/UI/Variants/WBP_X_Desktop.WBP_X_Desktop_C")
 */
#define UMG_VARIANT_CLASSES_META TEXT("VariantClasses")
