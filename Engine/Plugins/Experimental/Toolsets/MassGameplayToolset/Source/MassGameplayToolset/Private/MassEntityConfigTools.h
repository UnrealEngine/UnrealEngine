// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SubclassOf.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MassEntityConfigTools.generated.h"

class UMassEntityConfigAsset;
class UMassEntityTraitBase;

/**
 * A trait resolved across a config's parent chain, paired with the config asset that owns the
 * winning instance. For an inherited trait, the owner is the parent config, not the one queried.
 */
USTRUCT(BlueprintType)
struct FMassConfigTraitRef
{
	GENERATED_BODY()

	/** The resolved trait instance. */
	UPROPERTY(BlueprintReadOnly, Category = "MassEntityConfig")
	TObjectPtr<UMassEntityTraitBase> Trait = nullptr;

	/** The config asset that owns Trait. Null if the owner isn't itself a UMassEntityConfigAsset
	 *  (e.g. Trait is embedded directly on a spawner actor). */
	UPROPERTY(BlueprintReadOnly, Category = "MassEntityConfig")
	TObjectPtr<UMassEntityConfigAsset> OwningConfig = nullptr;
};

/**
 * Builds and inspects the trait composition of Mass entity config assets, so an agent can
 * author a config and iterate on it: add and remove traits, set the parent config, inspect the
 * own and resolved trait sets, and validate the result before a Play-In-Editor run.
 */
UCLASS(BlueprintType, Hidden)
class UMassEntityConfigTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns the traits declared directly on a Mass entity config, in declaration order.
	 * Traits inherited from a parent config are not included - use GetCombinedTraits for the
	 * resolved set the entity template is built from.
	 *
	 * @param Config The Mass entity config asset to read.
	 * @return The config's own traits, in declaration order, or an empty array if it has none.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static TArray<UMassEntityTraitBase*> GetTraits(UMassEntityConfigAsset* Config);

	/**
	 * Returns the traits resolved across the config's parent chain - the unique set the entity
	 * template is actually built from - flattened and de-duplicated. Parent traits come first;
	 * a child trait of the same class and overlapping ValidTargetConfig overrides the parent's.
	 *
	 * @param Config The Mass entity config asset to resolve.
	 * @return The flattened, de-duplicated trait set, in resolution order, each paired with its
	 *   owning config asset; empty if the chain resolves no traits.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static TArray<FMassConfigTraitRef> GetCombinedTraits(UMassEntityConfigAsset* Config);

	/**
	 * Adds a trait of TraitClass to the config and returns the instance. Find-or-create: if the
	 * config already resolves a trait of that class (its own or inherited) that instance is
	 * returned and nothing is added, so calling this twice with the same class is idempotent.
	 * Adding a new trait is transacted and dirties the package; the find-and-return path changes
	 * nothing.
	 *
	 * When the resolved instance is inherited, it is owned by the parent config, not by Config.
	 *
	 * @param Config The Mass entity config asset to add to.
	 * @param TraitClass The concrete trait class to add.
	 * @return The added or existing trait instance.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static UMassEntityTraitBase* AddTrait(UMassEntityConfigAsset* Config, TSubclassOf<UMassEntityTraitBase> TraitClass);

	/**
	 * Removes the config's own trait of the exact given class. Returns true if one was removed,
	 * false if none was present (so a remove-if-present call is cheap and does not raise for an
	 * absent trait). Inherited traits are not affected - remove those from the parent config that
	 * declares them. Transacted.
	 *
	 * @param Config The Mass entity config asset to remove from.
	 * @param TraitClass The exact trait class to remove.
	 * @return True if a trait was removed, false if none matched.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static bool RemoveTrait(UMassEntityConfigAsset* Config, TSubclassOf<UMassEntityTraitBase> TraitClass);

	/**
	 * Sets the config's parent, from which traits are inherited and overridden. Transacted and
	 * dirties the package. Clearing an existing parent is not currently supported.
	 *
	 * @param Config The Mass entity config asset whose parent to set.
	 * @param Parent The config to inherit from.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static void SetParentConfig(UMassEntityConfigAsset* Config, UMassEntityConfigAsset* Parent);

	/**
	 * Builds the entity template in the editor world and reports validation problems - a cheap
	 * pre-PIE check on the config's trait composition. Each entry names the trait and the issue,
	 * captured from the Mass debugger event channel (the same source the entity-config editor's
	 * message log uses):
	 *   - "<Trait>: missing required element <Type> - provided by: <traits>" (with the traits that
	 *     could supply it, when known),
	 *   - "<Trait>: trait-specific validation failed" (e.g. a visualization trait with no mesh),
	 *   - "<Trait>: element <Type> already added by <OtherTrait>" (a non-fatal duplicate warning).
	 *
	 * An empty result means nothing was flagged. Note that duplicate-element entries are warnings,
	 * not hard failures, so a non-empty result does not always mean the template fails to build.
	 * Play-In-Editor remains the way to confirm the config behaves as intended.
	 *
	 * @param Config The Mass entity config asset to validate.
	 * @return The validation problems, one per trait/issue, or an empty array when none were flagged.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static TArray<FString> ValidateConfig(UMassEntityConfigAsset* Config);
};
