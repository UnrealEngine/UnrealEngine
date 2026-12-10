// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"
#include "Misc/NotNull.h"
#include "Materials/MaterialParameters.h"

class UMaterial;
class UMaterialFunctionInterface;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMaterialBakeAsset;
class UObject;
class UTexture;
struct FMaterialBakeOutput;
struct FMaterialBakeParameterOverride;
struct FMaterialBakeEntry;
struct FMaterialBakeOptions;
enum class EMaterialBakeRenderSize : uint8;
enum class EMaterialBakeTextureChannel : uint8;
enum EMaterialProperty : int;

namespace UE::MaterialBakeTool::Private
{
struct FValidationMessage
{
	bool bIsError = false;
	FText Text;
};

struct FValidationResult
{
	TArray<FValidationMessage> Messages;

	/**
	 * Entry indices in an order where every producer of a chained output comes before its consumers.
	 *
	 * Empty if there are errors.
	 */
	TArray<int32> BakeOrder;

	bool HasErrors() const;
};

/**
 * The parameter types a target material can copy from the entry's source material through
 * ParametersToCopy.
 */
inline constexpr EMaterialParameterType CopyableParameterTypes[] =
{
	EMaterialParameterType::Scalar,
	EMaterialParameterType::Vector,
	EMaterialParameterType::DoubleVector,
	EMaterialParameterType::Texture,
	EMaterialParameterType::StaticSwitch,
	EMaterialParameterType::StaticComponentMask
};

/**
 * Find the value a target material copies for Parameter: Material's value for the first of
 * CopyableParameterTypes that Material has the parameter as.
 *
 * Returns false if Material has no such parameter.
 */
bool FindCopyableParameterValue(const UMaterialInterface& Material, const FMaterialParameterInfo& Parameter, FMaterialParameterValue& OutValue);

/**
 * Whether a target material sets a copied static Value on its instance of Parent.
 *
 * Any static value set on an instance compiles a new permutation, which needs Parent's editor-only
 * graph. So a static value is set only if it changes the permutation: Parent has the same static
 * parameter, with a different value.
 */
bool ShouldCopyStaticValue(const UMaterialInterface& Parent, const FMaterialParameterInfo& Parameter, const FMaterialParameterValue& Value);

/** The supersampling factor a render size mode asks for: 2 or 4, or 1 for the modes that don't supersample. */
int32 GetRequestedSupersampleScale(EMaterialBakeRenderSize Mode);

/**
 * The supersampling factor an output renders at: its mode's requested factor, reduced to the largest
 * whole factor that keeps both axes within IMaterialBakingModule::GetMaxBakeTextureSize.
 *
 * Never less than 1, so an output too large to supersample renders at its Size.
 *
 * Both axes use the same factor, so each output texel covers a square block of rendered texels and
 * the material samples its textures isotropically.
 */
int32 GetSupersampleScale(const FMaterialBakeOutput& Output);

/** The size an output's material is rendered at: RenderSize for Custom, otherwise Size times GetSupersampleScale. */
FIntPoint GetRenderSize(const FMaterialBakeOutput& Output);

/** Whether a texture is a virtual texture, which a bake rejects as a source because it can't verify residency. */
bool IsVirtualTextureSource(const UTexture& Texture);

/** The error reported when an entry's material samples a virtual texture. */
FText GetVirtualTextureSourceError(const UTexture& Texture, const FText& EntryLabel);

/**
 * Whether a bake reads Property's value from the material, rather than writing its default.
 *
 * Unlike UMaterialInterface::IsPropertyActive, this counts the properties the Substrate export rebuilds
 * from a material's Front Material, which IsPropertyActive reports as unused for such materials.
 */
bool IsPropertyUsedByBake(TNotNull<const UMaterialInterface*> Material, EMaterialProperty Property);

/** Map a texture-channel selection to its index (R,G,B,A -> 0,1,2,3); None -> INDEX_NONE. */
int32 ToTextureChannelIndex(EMaterialBakeTextureChannel Channel);

/**
 * Check that a list of entries can be baked, and resolve the order chained entries bake in.
 *
 * SharedOverrides are the container's overrides, which apply to every entry.
 *
 * Takes a plain list so that a container other than the bake asset can reuse it.
 */
FValidationResult ValidateEntries(TConstArrayView<FMaterialBakeEntry> Entries, TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides);

/**
 * Check that entries can be baked from a container with the given shared overrides and output path.
 *
 * bWillWriteAssets adds checks for asset outputs: OutputPath must support creating or updating
 * assets, and target material assets must not use transient outputs.
 *
 * Packages are not saved here.
 */
FValidationResult ValidateBake(TConstArrayView<FMaterialBakeEntry> Entries, TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides, const FString& OutputPath, bool bWillWriteAssets);

/**
 * Check that a bake asset can be baked.
 *
 * Shared by the bake call, which refuses to bake if there are errors, and IsDataValid.
 */
FValidationResult ValidateBakeAsset(const UMaterialBakeAsset& Asset, bool bWillWriteAssets);

/**
 * Resolve selected entries and their transitive texture dependencies, preserving asset order.
 *
 * Does not validate materials.
 */
FValidationResult SelectBakeEntries(TConstArrayView<FMaterialBakeEntry> Entries, TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides, TConstArrayView<FName> EntryNames, TArray<int32>& OutEntryIndices);

/**
 * Fill OutEntries with the selected entries and their dependencies, then validate them.
 *
 * The result's BakeOrder indexes OutEntries.
 *
 * Material overrides are applied before validation.
 *
 * Returned entries already contain the effective parameter overrides. Execution must not merge
 * the asset's shared overrides into them again.
 */
FValidationResult PrepareBake(const UMaterialBakeAsset& Asset, const FMaterialBakeOptions& Options, TArray<FMaterialBakeEntry>& OutEntries);

/** The output path a bake asset writes to: its OutputPath, or /Game when that's empty. */
FString GetOutputPath(const UMaterialBakeAsset& Asset);

/**
 * The shared overrides with the entry's applied on top.
 *
 * An entry override replaces a shared override for the same parameter, and keeps the shared
 * override's position in the list.
 *
 * Only effective texture references contribute dependencies; shadowed references are not used.
 */
TArray<FMaterialBakeParameterOverride> GetEffectiveOverrides(TConstArrayView<FMaterialBakeParameterOverride> SharedOverrides, const FMaterialBakeEntry& Entry);

/**
 * A transient dynamic instance with Material's parameter values, to set overrides on.
 *
 * A dynamic instance can't be a parent, so if Material is one, the new instance is parented to
 * Material's parent and copies the values Material overrides.
 */
UMaterialInstanceDynamic* CreateDynamicInstance(TNotNull<UMaterialInterface*> Material);

/**
 * Whether the material has the editor-only graph that baking compiles from.
 *
 * A cooked material keeps it only if the cook included its optional editor data, so this checks
 * for that data rather than for a cooked package.
 */
bool HasEditorOnlyGraph(const UMaterial& Material);

/**
 * Whether the function has its editor-only graph.
 *
 * Pass the base function, not a function instance.
 */
bool HasEditorOnlyGraph(const UMaterialFunctionInterface& Function);

#if WITH_DEV_AUTOMATION_TESTS
/**
 * Makes HasEditorOnlyGraph report false for the given materials and functions while in scope,
 * so tests can exercise the missing-graph failure path. Content with its graph stripped can't be
 * created in a test.
 *
 * Nesting is not supported.
 */
class FScopedSimulateMissingGraph
{
public:
	explicit FScopedSimulateMissingGraph(TConstArrayView<const UObject*> Objects);
	~FScopedSimulateMissingGraph();

	UE_NONCOPYABLE(FScopedSimulateMissingGraph);
};

/**
 * Makes validation treat Substrate as enabled or disabled while in scope, so tests can check the
 * property warnings for both renderers in one project.
 *
 * Nesting is not supported.
 */
class FScopedSimulateSubstrate
{
public:
	explicit FScopedSimulateSubstrate(bool bEnabled);
	~FScopedSimulateSubstrate();

	UE_NONCOPYABLE(FScopedSimulateSubstrate);
};
#endif
}
