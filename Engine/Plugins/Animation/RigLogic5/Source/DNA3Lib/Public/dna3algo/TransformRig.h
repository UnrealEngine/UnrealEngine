// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3algo/Defs.h"
#include "dna3algo/Types.h"

#include <dna3/DNA.h>

#include <tdm/Types.h>

namespace dna3algo {

// Translate, rotate and scale a whole rig in place: every point of the rig
// moves as x' = s * R * (x - pivot) + pivot + translation, R the unit
// quaternion `rotation` (XYZW) and s the one value the three elements of
// `scale` hold, and the stored data is rewritten so the rig evaluates to
// the same shapes, moved. The Descriptor is unchanged: no
// unit, axis or convention moves.
//
// A joint's translation, neutral and delta, is stated in its parent's
// frame - the world for a root; its rotation delta composes onto its
// neutral in the joint's own frame (neutral * delta), which turns with the
// joint. Rewritten columns, per resident chunk:
//   * every length scales by s about the origin - the columns
//     convertTranslationMeasure rescales, each as that conversion rescales
//     it
//   * mesh positions and the neutral translations of root joints move as
//     points; a mesh's normals and its blend-shape target deltas rotate as
//     directions, never shifted by the pivot or the translation
//   * a root joint's neutral rotation composes with R: a quaternion record
//     q becomes R * q, a Euler record is re-read through the Descriptor's
//     rotation convention and written in its principal branch
//   * a root joint's translation rows, in a delta block or an RBF solver,
//     rotate
// Everything else is invariant: non-root records, every rotation and scale
// row, every quantity of a joint's own frame (twist and swing axes and
// weights, constraint vectors and offset rotations and scales, split joint
// rotations), skin weights, UVs, controls and ML data. A root's neutral
// scale stays.
//
// Refusals carry the reason in Result::status, nothing mutated, the first
// that applies in this order: the arguments, the backing, then fragment by
// fragment the hierarchy, a scale's row tables, the Unrepresentable data
// outside the row tables, the root records, and under a rotation the row
// tables chunk by chunk; within one constraint list, transform scatter op
// or row table, a joint outside the set refuses ahead of a root, wherever
// each stands. They are
// NullArgument; ImmutableBacking; InvalidConfig - a scale whose elements
// are not each finite and positive and the three equal (bit for bit: no
// tolerance), a rotation that is not a finite unit quaternion
// (within 1e-3 of unit length), a translation or pivot that is not finite,
// or a pivot whose scaled value or offset overflows a float;
// InvalidDeltaRow - as convertTranslationMeasure, under a scale, and a row
// table off its shape under a rotation; InvalidSource, under a rigid move
// alone - a rotation, a translation, or a scale about a pivot off the
// origin: a joint defined in two chunks, a joint whose parent is no joint
// of the transformed set or whose chain reaches no root (a cycle), a root
// whose neutral translation (or, under a rotation, rotation) lies past its
// column, a constraint on a joint outside the set, and under a rotation a
// root's Euler neutral beside a Descriptor whose rotation convention is
// unknown, or a translation row or a transform scatter op's translation
// output naming a joint outside the set (whether it is a root is unknown);
// Unrepresentable for:
//   * under a scale, a transform scatter op writing a translation row (its
//     network's outputs would need the scale)
//   * under a rigid move, a transform or direction constraint on a root (it
//     reads its targets in the world, and how it blends them is the
//     evaluator's)
//   * under a rotation, on a root joint: a translation component whose
//     rotated value has no row of its table to land in (beyond a millionth
//     of its vector's largest element, which is dropped as rounding) or is
//     held by two rows one of which is non-zero; an RBF solver's
//     translation rows that hold a component twice or whose held axes R
//     does not keep, zero or not (the solver reads the root's live
//     translation through them); a transform scatter op writing its
//     translation.
// A delta block row is an output: a zero cell of one refuses nothing. A row
// table with no column is neither checked nor rewritten.
//
// A transform that maps every point onto itself - the identity (zero
// translation, rotation (0, 0, 0, +-1), scale (1, 1, 1), any pivot) - rewrites
// nothing and checks no data: Ok with Result.data 0 behind NullArgument,
// InvalidConfig, the fragment overload's ImmutableBacking and the DNA
// overload's CommitFailed; one whose pivot and translation cancel is the
// scale about the origin. The DNA overload transforms the fragments whose
// backing is Mutable: any other one is checked first, left as it is where
// the transform would rewrite nothing of it, and refuses the call -
// CommitFailed where it holds a unit that is not loaded, else the
// transform's own refusal of it, else ImmutableBacking where the transform
// would rewrite it - with nothing transformed;
// roots and parents are checked over every loaded fragment. It is atomic
// over the set: every fragment it transforms is checkpointed and all are
// restored on a refusal; SwapFailed reports a restore that failed - the set
// is then partly transformed and to be discarded. Result.data = the
// fragments transformed. `memRes` backs the transform's scratch (nullptr =
// the pma default resource); nothing allocated outlives the call.
DNA3ALGO_API Result transformRig(dna3::Fragment* fragment,
                                 tdm::fvec3 translation,
                                 tdm::fvec4 rotation,
                                 tdm::fvec3 scale,
                                 tdm::fvec3 pivot = {},
                                 dna3::MemoryResource* memRes = nullptr);
DNA3ALGO_API Result transformRig(dna3::DNA* dna,
                                 tdm::fvec3 translation,
                                 tdm::fvec4 rotation,
                                 tdm::fvec3 scale,
                                 tdm::fvec3 pivot = {},
                                 dna3::MemoryResource* memRes = nullptr);

}  // namespace dna3algo
