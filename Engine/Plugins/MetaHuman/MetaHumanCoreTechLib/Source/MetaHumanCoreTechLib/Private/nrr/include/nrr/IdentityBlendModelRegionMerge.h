// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <nrr/IdentityBlendModel.h>

#include <string>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

//! What MergeRegionModesIntoIdentityModel did. bRegionFound == false means the model was untouched.
struct RegionMergeResult
{
    bool bRegionFound = false; //!< whether the main model has the named region
    int regionIndex = -1;      //!< index of the region in the main model
    int modesReplaced = 0;     //!< number of modes after the swap
    int regionVertices = 0;    //!< vertices in the main model's region
    int matched = 0;           //!< main region verts that received modes from the donor
    int unmatched = 0;         //!< main region verts with no donor match (zero-filled)
};

/**
 * Merge a standalone identity model into @p mainModel by replacing the modes of an existing region,
 * named @p regionName. Nothing here is specific to any one region.
 *
 * The need arises whenever a region's training database held little variance: its basis comes out
 * near-zero, the patch sits at the archetype and fitting it is a no-op. The neck is the worked
 * example - the shared identity model has uniform necks, so the head fits and the neck does not,
 * and a dedicated neck model built from its own database supplies the missing basis, but any
 * region can be donated to the same way.
 *
 * The main model's region vertex ids, blend weights and mean are left untouched, so the
 * partition-of-unity that PatchBlendModel relies on -- every global vertex a weighted blend of its
 * patches, weights summing to one -- is preserved and the neutral mesh is unchanged. Only the
 * region's deformation basis becomes non-trivial, after which the existing solvers optimize it with
 * no solver changes at all.
 *
 * Modes are matched by vertex id, not by position in the region: for each vertex of the main
 * region the row-triplet from the donor with a matching id is copied, and main vertices absent from
 * the donor are zero-filled, so they simply do not move under the new modes. The two models are
 * built from different databases and select slightly different "varying" vertex subsets, so
 * matching by index would silently misalign the basis.
 *
 * Note this changes the model's mode count, and therefore the length of the parameter vector a
 * solve produces. States from before and after a merge are not comparable element-wise.
 *
 * Two things the caller has to get right:
 *
 * - The donor's modes must NOT be pre-multiplied by its blend weights. IdentityBlendModel applies a
 *   region's weights to its modes when it builds the model matrix, and this function deliberately
 *   keeps the *main* model's weights, so the donor basis picks up the main model's falloff. A donor
 *   built with pre-multiplied modes is silently weighted twice.
 * - @p matched == 0 in the result is the signature of a donor whose vertex ids live in a different
 *   index space than the main model's (the models must share the same combined [joints; meshes]
 *   layout). That leaves an all-zero basis and raises no error, so check @p matched, not just
 *   @p bRegionFound.
 *
 * Only the D == 3 pure-geometry layout is supported; the combined IdentityBlendModel<T, -1> layout
 * would need a runtime row stride in place of the 3 this implementation assumes.
 *
 * @param mainModel   modified in place; untouched when @p regionName is absent
 * @param donorModel  source of the replacement modes; its matching region, else its region 0
 * @param regionName  region to replace in both models
 */
template <class T>
RegionMergeResult MergeRegionModesIntoIdentityModel(IdentityBlendModel<T>& mainModel,
                                                    const IdentityBlendModel<T>& donorModel,
                                                    const std::string& regionName);

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
