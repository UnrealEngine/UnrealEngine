// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Measurement-unit conversion, in place. Every stored value expressed in the
// Descriptor's translationMeasure / rotationMeasure is rescaled and the Descriptor
// updated, so the fragment reads consistently in the target unit afterwards.
//
// Covered columns:
//   * translation measure - joint neutral translations, delta block and RBF
//     solver translation rows, mesh geometry positions, blend-shape target
//     deltas, joint visual-metadata radii, RBF kernel radii of solvers
//     whose rows are translation rows - by the factor s, a Gaussian
//     solver's by sqrt(s), its weight being exp(-d / r^2) over the distance
//     d. (Normals and UVs are unitless; scales are ratios.)
//   * rotation measure    - Euler-stored rotations: joint neutral rotations
//     of Euler-tagged joints, delta block and RBF solver rows of the Euler
//     family, Euler-tagged SplitJoint entry rotations; every RBF kernel
//     radius by the factor f - a Euclidean solver's over Euler rows by
//     f^2, by f^1.5 where its kernel is the Gaussian, its distance moving
//     with its rows.
//     (Quaternion components are dimensionless and never rescaled; RBF /
//     ML control WEIGHTS are unitless by construction.)
//
// An ML transform scatter's rows are deliberately untouched: its operation
// records the measures they are stored in, and evaluation converts at
// runtime.
//
// Unit rescaling is per component, so sparse delta rows convert row-wise
// with no completeness requirement. Every entry point is a no-op success
// when the Descriptor already reads the target unit; refusals (nothing
// mutated) carry the reason in Result::status: NullArgument,
// ImmutableBacking, InvalidTarget, InvalidSource, InvalidDeltaRow - a
// malformed row table, or a Euclidean RBF solver whose rows span more than
// one unit space (lengths, Euler angles, dimensionless components). Both
// conversions refuse such a solver, and each refuses a Gaussian Euclidean
// solver whose radius is automatic over the rows it rescales - translation
// rows, Euler rows - which the evaluator recomputes as r * f.
//
// A rotation row's attribute family decides whether it rescales; a joint's
// neutralRotationAttributes tag decides for its neutral record. The DNA
// overloads convert the fragments whose backing is Mutable: any other one
// is checked first, left as it is where it reads the target unit already,
// and refuses the call - CommitFailed where it holds a unit that is not
// loaded, ImmutableBacking where the conversion would rescale it, else the
// conversion's own refusal - with nothing converted; a Fragment overload
// refuses such a fragment at the target as off it. They are atomic over
// the set (every fragment they convert checkpointed, all restored on any
// refusal); SwapFailed reports the one breach of that atomicity, a restore
// that failed - not a refusal: the set is partly converted and to be
// discarded.

#include "dna3algo/Defs.h"
#include "dna3algo/Types.h"

#include <dna3/DNA.h>

namespace dna3algo {

// `memRes` backs the staging (nullptr = the pma default resource); nothing
// allocated outlives the call.
DNA3ALGO_API Result convertTranslationMeasure(dna3::Fragment* fragment,
                                              dna3::TranslationMeasure target,
                                              dna3::MemoryResource* memRes = nullptr);
DNA3ALGO_API Result convertTranslationMeasure(dna3::DNA* dna,
                                              dna3::TranslationMeasure target,
                                              dna3::MemoryResource* memRes = nullptr);

DNA3ALGO_API Result convertRotationMeasure(dna3::Fragment* fragment,
                                           dna3::RotationMeasure target,
                                           dna3::MemoryResource* memRes = nullptr);
DNA3ALGO_API Result convertRotationMeasure(dna3::DNA* dna, dna3::RotationMeasure target, dna3::MemoryResource* memRes = nullptr);

}  // namespace dna3algo
