// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SubclassOf.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "MassEntityConfigTools.generated.h"

class UMassEntityConfigAsset;
class UMassEntityTraitBase;

/**
 * A trait resolved across a config's parent chain, paired with the config asset that owns the
 * winning instance. To edit the trait, pass Trait to ObjectTools.set_properties, then save
 * OwningConfig with AssetTools.save_assets - for an inherited trait that is the parent config,
 * not the one queried. OwningConfig is null when the owning config is embedded on a non-asset
 * object (e.g. a spawner actor) rather than stored in a UMassEntityConfigAsset.
 */
USTRUCT(BlueprintType)
struct FMassConfigTraitRef
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MassEntityConfig")
	TObjectPtr<UMassEntityTraitBase> Trait = nullptr;

	UPROPERTY(BlueprintReadOnly, Category = "MassEntityConfig")
	TObjectPtr<UMassEntityConfigAsset> OwningConfig = nullptr;
};

/**
 * Builds and inspects the trait composition of Mass entity config assets, so an agent can
 * author a config and iterate on it: add and remove traits, set the parent config, inspect the
 * own and resolved trait sets, and validate the result before a Play-In-Editor run.
 *
 * Trait *property* editing is deliberately left to the generic ObjectTools - pass a trait
 * returned by GetTraits / AddTrait to ObjectTools.set_properties (for example to set
 * ValidTargetConfig so a trait only builds on the server), which handles the property write,
 * dirties the package, and participates in the editor transaction. Persist with
 * AssetTools.save_assets. Create the config asset itself with DataAssetTools.create.
 *
 * Structural edits change the resulting archetype, and the entity template is cached per config:
 * a config edited while PIE is running will not take effect until the template is rebuilt, so
 * the iteration loop is edit -> save -> (re)start PIE -> observe.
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
	 * To edit a returned trait, pass it to ObjectTools.set_properties (for example
	 * {"ValidTargetConfig": "Server"}), then save with AssetTools.save_assets.
	 *
	 * @param Config The Mass entity config asset to read.
	 * @return The config's own traits, in declaration order.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static TArray<UMassEntityTraitBase*> GetTraits(UMassEntityConfigAsset* Config);

	/**
	 * Returns the traits resolved across the config's parent chain - the unique set the entity
	 * template is actually built from - flattened and de-duplicated. Parent traits come first;
	 * a child trait of the same class and overlapping ValidTargetConfig overrides the parent's.
	 *
	 * Each entry pairs the resolved trait with the config asset that owns it, so an edit can be
	 * directed at - and saved on - the right package: an inherited trait is owned by the parent
	 * config, not by the one queried. Edit via ObjectTools.set_properties on the entry's Trait,
	 * then save its OwningConfig with AssetTools.save_assets.
	 *
	 * @param Config The Mass entity config asset to resolve.
	 * @return The flattened, de-duplicated trait set, in resolution order, each paired with its
	 *   owning config asset.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static TArray<FMassConfigTraitRef> GetCombinedTraits(UMassEntityConfigAsset* Config);

	/**
	 * Adds a trait of TraitClass to the config and returns the instance, ready to edit with
	 * ObjectTools.set_properties. Find-or-create: if the config already resolves a trait of that
	 * class (its own or inherited) that instance is returned and nothing is added, so calling this
	 * twice with the same class is idempotent. Adding a new trait is transacted and dirties the
	 * package; the find-and-return path changes nothing.
	 *
	 * Note: when the resolved instance is inherited, it is owned by the parent config, not by
	 * Config - save that owning config (see GetCombinedTraits, which reports the owner) rather than
	 * this one after editing it.
	 *
	 * @param Config The Mass entity config asset to add to.
	 * @param TraitClass The concrete trait class to add (discover options with ObjectTools.search_subclasses).
	 * @return The added or existing trait instance.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static UMassEntityTraitBase* AddTrait(UMassEntityConfigAsset* Config, TSubclassOf<UMassEntityTraitBase> TraitClass);

	/**
	 * Removes the config's own trait of the exact given class. Returns true if one was removed,
	 * false if none was present (so a remove-if-present call is cheap and does not raise). Inherited
	 * traits are not affected - remove those from the parent config that declares them. Transacted.
	 *
	 * @param Config The Mass entity config asset to remove from.
	 * @param TraitClass The exact trait class to remove.
	 * @return True if a trait was removed, false if none matched.
	 */
	UFUNCTION(meta = (AICallable), Category = "MassEntityConfig")
	static bool RemoveTrait(UMassEntityConfigAsset* Config, TSubclassOf<UMassEntityTraitBase> TraitClass);

	/**
	 * Sets the config's parent, from which traits are inherited and overridden. Transacted and
	 * dirties the package. Raises if Parent is null or if the assignment would form a cycle in the
	 * parent chain. (Clearing an existing parent is not currently supported.)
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
