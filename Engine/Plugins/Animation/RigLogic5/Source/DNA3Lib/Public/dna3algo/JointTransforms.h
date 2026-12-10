// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Interactive snapshot of a fragment's joint transforms. Holds VALUES only
// (never n2io Buffers - immune to handle staleness): the constructor reads
// the neutral T/R/S columns once, converts through the source Descriptor's
// rotation conventions, and every transform is a tdm::fmat4 in tdm's
// row-vector convention (points transform as v * M, so
// world(child) = local(child) * world(parent)).
//
// NOT a pipeline pass, and NO reparenting - hierarchy changes are
// structural edits, not value edits.

#include "dna3algo/Defs.h"
#include "dna3algo/Types.h"

#include <dna3/types/Aliases.h>

#include <n2io/PersistentId.h>

#include <tdm/TDM.h>

#include <cstdint>

namespace dna3 {

class Fragment;

}  // namespace dna3

namespace dna3algo {

class DNA3ALGO_API_TYPE JointTransforms {
public:
    // Snapshot the fragment's joints for `lod`. The ACTIVE joints - those
    // active at `lod` (`activeAt`) - are the session's subjects:
    // contained, read, edited, re-anchored and committed. Every other joint
    // of the fragment's chunks is read for
    // composition only (an
    // active joint's world runs through an inactive ancestor's stored
    // transform, the shape validate reports as an inactive parent
    // reference) and is otherwise unknown to the session: not contained,
    // read as the identity, a set on it refused, never written. Read per
    // joint: the wire T/R/S columns
    // (absent entries read as the identity defaults), the parent, and the
    // Descriptor's rotation measure/sequence/signs. A record is
    // unreadable when a component is non-finite or, for a non-zero Euler
    // triple (the zero triple is the identity under every convention), the
    // Descriptor's convention is unknown: the joint composes that record's
    // identity default (zero translation, identity rotation, unit scale),
    // and any commit that stages it - whatever the edit - refuses with
    // InvalidSource: its locals were composed from a default the record
    // never held, so a setLocal re-authoring it would persist that default;
    // the repair is the record itself, through the Joints view. A
    // quaternion record of any positive norm reads as the rotation it
    // scales; the all-zero record is the identity. A parent cycle among
    // the joints read is cut at its joint of the lowest id, which the
    // session holds as a root; the stored parent cell is never written.
    // While the fragment holds its descriptor unloaded, or its LOD
    // statement cannot be read (lodsOf), the session holds no joint; commit
    // to a fragment holding its descriptor unloaded refuses Incomplete.
    DNA3ALGO_API_MEMBER JointTransforms(const dna3::Fragment& fragment,
                                        std::uint32_t lod,
                                        dna3::MemoryResource* memRes = nullptr);
    DNA3ALGO_API_MEMBER JointTransforms(JointTransforms&& other) noexcept;
    DNA3ALGO_API_MEMBER JointTransforms& operator=(JointTransforms&& other) noexcept;
    JointTransforms(const JointTransforms&) = delete;
    JointTransforms& operator=(const JointTransforms&) = delete;
    DNA3ALGO_API_MEMBER ~JointTransforms();

    DNA3ALGO_API_MEMBER bool contains(n2io::PersistentId joint) const;

    // Preconditioned on contains(joint); an unknown joint reads as identity.
    // Both are lazy: worlds compose parent chains on demand and memoize -
    // under const, so a session is used from one thread at a time.
    DNA3ALGO_API_MEMBER tdm::fmat4 localOf(n2io::PersistentId joint) const;
    DNA3ALGO_API_MEMBER tdm::fmat4 worldOf(n2io::PersistentId joint) const;

    enum class ChildPolicy : std::uint8_t {
        KeepLocal,  // children ride along: their locals unchanged, worlds move
        KeepWorld,  // active children pinned: worlds unchanged, locals recomputed; an inactive child and its subtree ride along
    };

    // Both answer whether the edit is staged; a refusal stages nothing, for
    // the joint or its children. Refused: a joint the session does not
    // contain; and a local the session computes - setWorld's, every
    // KeepWorld re-anchor - that does not reproduce the world it was
    // computed for, or a KeepWorld edit under which a world below a
    // re-anchored child, riding along on its unchanged local, would not be
    // reproduced (the residue accepted at the child's extent is an absolute
    // error its descendants' cancelling offsets can carry to a far smaller
    // one). Reproduced: the local finite and affine (its homogeneous column
    // within the 1e-5 commit admits), and
    // the world recomposed from it as worldOf composes it (local * the
    // chain's world; a re-anchored child's * the edited joint's new world,
    // through ancestors never inverted) within 1e-4 of the one asked for -
    // the requested world, the child's before the edit - each row of the
    // linear block relative to its own largest element, each translation
    // component relative to the larger of itself and the linear block's
    // largest element: never the composing matrix's translation, which the
    // recomposition cancels and whose rounding, a far parent's, would
    // otherwise swallow the position asked for, and never a larger
    // component beside it - so a position float cannot place under the
    // chain is refused, and one at the origin under a parent some 1e3 units
    // away still clears the rounding. The result alone is checked, never the
    // determinant: the inverse is tdm::affine::inverse, each row of the
    // linear block over its own power of two, so a uniform scale anywhere in
    // float's range (1e-20, 1e30) and scales spanning float's range across
    // axes ((1e-25, 1e-25, 1e20), (1e-30, 1e-30, 1e30)) invert where the raw
    // determinant or a raw cofactor underflows or overflows; an axis whose
    // reciprocal leaves float's range inverts to infinity, a non-finite or
    // singular ancestor to the zero matrix, and either local is refused as
    // reproducing nothing. A direct setLocal stages the caller's own matrix
    // as given; whether it has a wire encoding is commit's call.
    // Setting a transform bitwise-equal to the current value is a no-op,
    // true: a clean joint stays clean, so commit writes nothing for it; a
    // staged joint keeps its value and takes what the repeat rests on, so a
    // setLocal repeating a world-derived local makes it a direct edit that
    // commit checks on no ancestor's account. A
    // KeepWorld re-anchor is (C_old * J_old) * J_new^-1 over the edited
    // joint's locals alone - the child's world under J's parent first, so
    // the magnitudes that cancel do so before the inverse scales them: the
    // ancestors are never inverted, so a local edit under a collapsed
    // ancestor re-anchors and commits; a world under one is refused, and a
    // setLocal re-authors the joint.
    DNA3ALGO_API_MEMBER bool setLocal(n2io::PersistentId joint,
                                      const tdm::fmat4& local,
                                      ChildPolicy policy = ChildPolicy::KeepLocal);
    DNA3ALGO_API_MEMBER bool setWorld(n2io::PersistentId joint,
                                      const tdm::fmat4& world,
                                      ChildPolicy policy = ChildPolicy::KeepLocal);

    // One write-back transaction: decompose every staged local through the
    // TARGET fragment's Descriptor conventions and write the wire columns;
    // Result.data = joints written. All-or-nothing: any refusal (a null
    // fragment NullArgument / an immutable one ImmutableBacking / a staged
    // joint missing from the target / a target whose
    // Euler convention is unknown while a staged rotation must be encoded
    // as Euler angles (InvalidTarget; a quaternion-stored joint needs no
    // convention, nor does a zero Euler record kept verbatim - the one
    // Euler record readable without one) /
    // a staged matrix that is not a representable affine TRS - projective,
    // non-finite, sheared, or mirrored unless held verbatim as below)
    // restores the target's original bytes. Clean joints are never touched.
    // A staged joint's rotation is decomposed through the TARGET's storage
    // and conventions, except that the records the target holds for the
    // joint are kept verbatim where they already describe the staged local:
    // S and R both when they compose its 3x3 block (a translation edit, a
    // KeepWorld re-anchor under one) - a mirrored stored scale (odd negative
    // components) survives only this way; a rotation or scale edit on it
    // refuses, since no decomposition can tell which axis carries the mirror
    // - R alone when it decodes
    // to the staged rotation (its sign, its Euler branch; q and -q compose
    // the same pose, the stored bytes stay); an absent or all-zero
    // quaternion record is no record to keep and is written as the identity
    // quaternion. A changed quaternion is written as decomposed, a changed
    // Euler triple in its principal branch. A local computed from a
    // caller's world (setWorld, and the KeepWorld re-anchors under it) rests
    // on its ancestors' rotations: commit refuses it with InvalidSource when
    // any ancestor's record is unreadable. The records are checked as one
    // set in the TARGET's frame: every active joint under a computed local
    // - setWorld's, every KeepWorld re-anchor, under a direct edit too -
    // must have the world its written records compose, through every
    // staged joint's written records and the target's own records for the
    // joints the commit leaves alone, reproduce within the setters' promise
    // the world the staged locals compose there, so holds within the
    // residue cannot add up along a chain nor be amplified by an
    // anisotropic ancestor, the target's included, or carried by a far
    // descendant's offset; a miss re-encodes the holds of the nearest
    // staged joint at or above it one level further - the signed stored
    // scale kept with the rotation re-encoded (a mirrored stored scale
    // survives a world-derived rotation), then nothing kept, a level the
    // joint cannot decompose at passed over - until the set reproduces,
    // and where no hold is left to give, InvalidTarget. The locals are what
    // a commit writes: a target whose ancestors differ from the session's
    // composes different worlds from them. A setLocal edit, and the KeepWorld
    // re-anchors under it, rest on no ancestor and are refused
    // on no ancestor's account - unless the child's own local, or the
    // edited joint's local before the edit, already rested on a world,
    // which the re-anchor carries forward.
    // commit is const: the staged edits SURVIVE it, so one
    // session can commit to any number of targets - the LOD variants of one
    // rig, each holding every staged joint; a variant that drops one refuses
    // as a whole.
    DNA3ALGO_API_MEMBER Result commit(dna3::Fragment* fragment) const;

private:
    struct Impl;
    dna3::ScopedPtr<Impl, dna3::PolyAllocatorDestroy<Impl>> pImpl;
};

}  // namespace dna3algo
