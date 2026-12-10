// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Coordinate-system conversion, in place: re-express every spatial quantity
// under the target conventions and update the Descriptor. The target is the
// axes, the rotation sequence, the rotation signs and the face winding. The
// rotation sequence is no free choice: a change of basis between declared
// frames is a signed permutation of the axes, Euler angles map linearly
// along it (each component lands on one relabelled component with a sign)
// and the converted sequence is the source sequence with every axis
// relabelled - detectRotationSequence names it, and a request for any other
// sequence refuses with InvalidRotationSequence, since it would re-express
// the angles nonlinearly and the Euler delta columns evaluators sum before
// building one rotation would no longer add up. A consumer that supports
// only some sequences steers the result through the destination frame:
// every sequence is the image of every other under some axis permutation.
//
// Every column converts by a sign or a relabelling alone, so a conversion is
// exact and the reverse conversion restores the source byte for byte - the
// faces of a pool dna3algo::validate reports excepted: each face's span
// reverses on its own, so faces sharing a pool position need not come out
// reversed, nor restore.
//
// Covered columns:
//   * joint neutral translations and scales (a scale component permutes
//     with its sign kept: the flips cancel in the similarity transform)
//   * joint neutral rotations, per the joint's neutralRotationAttributes
//     tag: Euler angles through the linear map; quaternions follow the
//     pseudovector rule (v' = det(C) * (v * C), w' = w) - no Euler round
//     trip, preserving the q vs -q distinction half-rotation solvers rely on
//   * delta block rows and RBF solver rows, each row by its own tag: a row
//     keeps its presence and its place, its tag relabels to the component
//     its value lands on and every cell takes that component's sign -
//     translation and Euler components, and the quaternion's imaginary
//     ones, as above; a scale row (a signed offset from neutral) relabels
//     with its cells unchanged; a quaternion W row is untouched
//   * SplitJoint entry rotations, per the entry's rotationAttributes
//   * transform and direction constraint offsets (a translation, a quaternion and
//     a scale each), the aim, up and world-up vectors (directions) and the
//     listed attributes (relabelled like a row's tag)
//   * mesh geometry positions and normals
//   * blend-shape target deltas (positional offsets)
//   * twist axes (RBF solvers, twists, swings), relabelled; a twist's
//     per-sign weights swap when the stored twist angle about the relabelled
//     axis changes sign (the quaternion component along it does)
//   * face winding: faces reverse their vertex order whenever the source
//     winding, re-read in the destination system (a handedness change flips
//     its meaning), disagrees with the target winding
//
// ML data is deliberately untouched: the ML units record the coordinate
// system they were trained in, and evaluation converts at runtime.
//
// A fragment in which a conversion would rewrite nothing and refuse nothing
// needs no declared source: under an undeclared one it is left byte for
// byte as it is, Ok, its Descriptor undeclared still. Nothing to rewrite
// are the face columns of a mesh holding no face, a list holding no
// element, a twist's weights beside no axis and a delta block holding no
// row and no cell, whatever group it names.
//
// Refusals (nothing mutated) carry the reason in Result::status:
// NullArgument, ImmutableBacking, InvalidTarget / InvalidSource,
// InvalidRotationSequence, InvalidDeltaRow (a row tag outside the storable
// set or a row table whose columns disagree on their shape - skipping
// either would publish the new convention over unconverted rows - a delta
// block holding a row and naming no group of the table, or, where faces
// reverse, a face table the reversal cannot address). The preflight runs
// before any byte is written.
//
// The DNA overload converts the fragments whose backing is Mutable: any
// other one is checked first, left as it is where the conversion would
// rewrite nothing of it, and refuses the call - CommitFailed where it holds
// a unit that is not loaded, ImmutableBacking where the conversion would
// rewrite it, else the conversion's own refusal - with nothing converted;
// the Fragment overload refuses such a fragment whether the conversion
// would rewrite it or not. It is atomic over the set: every fragment it
// converts is checkpointed and all are restored on a refusal or a storage
// failure; SwapFailed reports the one breach of that atomicity, a restore
// that failed - the set is then partly converted and to be discarded.

#include "dna3algo/Defs.h"
#include "dna3algo/Types.h"

#include <dna3/DNA.h>

#include <tdm/CoordSys.h>
#include <tdm/Types.h>

namespace dna3algo {

// The rotation sequence a rig declared in `source` under `sourceSequence`
// reads as in `target`: the source sequence with every axis relabelled
// through the change of basis. An invalid frame or an unknown sequence
// relabels nothing and returns `sourceSequence`.
DNA3ALGO_API tdm::rot_seq detectRotationSequence(tdm::coord_sys source, tdm::rot_seq sourceSequence, tdm::coord_sys target);

// `targetSequence` must be detectRotationSequence(source, source sequence,
// target). `targetWinding` = Invalid keeps the source's declared winding
// (faces still reverse on a handedness change so that declaration stays
// true); CCW / CW declare the target's; any other value is an invalid
// target. `memRes` backs the conversion's scratch (nullptr = the pma default
// resource); nothing allocated outlives the call.
DNA3ALGO_API Result convertCoordinateSystem(dna3::Fragment* fragment,
                                            tdm::coord_sys target,
                                            tdm::rot_seq targetSequence,
                                            tdm::rot_sign targetSigns,
                                            dna3::FaceWinding targetWinding,
                                            dna3::MemoryResource* memRes = nullptr);
DNA3ALGO_API Result convertCoordinateSystem(dna3::DNA* dna,
                                            tdm::coord_sys target,
                                            tdm::rot_seq targetSequence,
                                            tdm::rot_sign targetSigns,
                                            dna3::FaceWinding targetWinding,
                                            dna3::MemoryResource* memRes = nullptr);

}  // namespace dna3algo
