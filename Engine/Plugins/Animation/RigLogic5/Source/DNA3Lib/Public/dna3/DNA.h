// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Filters.h"
#include "dna3/Fragment.h"
#include "dna3/Types.h"
#include "dna3/types/Aliases.h"
#include "dna3/types/Objects.h"
#include "dna3/views/DeltaBlockProxy.h"

#include <n2io/Buffer.h>
#include <n2io/Streaming.h>
#include <n2io/Unit.h>
#include <n2io/Utils.h>
#include <pma/ScopedPtr.h>

#include <cstdint>
#include <type_traits>

namespace dna3 {

// Per-object flag bits in the identity tables' `flags` column. Bit 0 =
// exported to the rig; higher bits reserved. Distinct from `dna3::flags`
// (per-unit bits).
namespace objectFlags {
constexpr std::uint32_t Exported = 1u << 0;
}  // namespace objectFlags

// Value 0x00 is the invalid / unbound state in every enum below.
enum class TranslationMeasure : std::uint8_t {
    Invalid = 0x00,
    CM = 0x01,
    M = 0x02,
};

enum class RotationMeasure : std::uint8_t {
    Invalid = 0x00,
    Degree = 0x01,
    Radian = 0x02,
};

// Face winding of triangulated mesh data, disambiguating front from back
// faces across DCCs.
enum class FaceWinding : std::uint8_t {
    Invalid = 0x00,
    CCW = 0x01,
    CW = 0x02,
};

// Schema UnitType codes for custom filters. Increasing ordinals in the
// schema's declaration order; n2io lays units out sorted by UnitType, so
// declaration order == on-disk order == the cascade-free authoring order
// (unit-major, LOD-inner tail-appends with no byte shift). Single source
// of truth for each unit's type: the `format` unit structs bind them via
// UnitDef. Pre-1.0 the codes are dense: a dropped unit's code is reused.
namespace units {

// Core units.
constexpr n2io::UnitType fragmentMetadata = 0u;
constexpr n2io::UnitType descriptor = 1u;

// The compositions: concrete characters over the parts.
constexpr n2io::UnitType compositionIdTable = 2u;

// Behavior units.
constexpr n2io::UnitType jointIdTable = 3u;
constexpr n2io::UnitType deltaBlock = 4u;
constexpr n2io::UnitType rawControlIdTable = 5u;
constexpr n2io::UnitType guiControlIdTable = 6u;
constexpr n2io::UnitType guiIdTable = 7u;
constexpr n2io::UnitType blendShapeChannelIdTable = 8u;
constexpr n2io::UnitType meshBlendShapeChannelMapping = 9u;
constexpr n2io::UnitType animatedMapIdTable = 10u;
constexpr n2io::UnitType animatedMapMapping = 11u;
constexpr n2io::UnitType expressionIdTable = 12u;
constexpr n2io::UnitType splitJointIdTable = 13u;
constexpr n2io::UnitType psdControlIdTable = 14u;
constexpr n2io::UnitType psdDefinitionIdTable = 15u;

// Geometry units.
constexpr n2io::UnitType meshIdTable = 16u;
constexpr n2io::UnitType meshGeometry = 17u;
constexpr n2io::UnitType meshSkin = 18u;
constexpr n2io::UnitType blendShapeTargets = 19u;
constexpr n2io::UnitType jointVisualMetadata = 20u;
constexpr n2io::UnitType jointSymmetry = 21u;
constexpr n2io::UnitType expressionPhaseMeshDeformation = 22u;
constexpr n2io::UnitType meshSymmetry = 23u;
constexpr n2io::UnitType splitMapIdTable = 24u;
constexpr n2io::UnitType splitMapMask = 25u;

// Materials units.
constexpr n2io::UnitType textureMapTypeIdTable = 26u;
constexpr n2io::UnitType textureMapIdTable = 27u;
constexpr n2io::UnitType textureMaskIdTable = 28u;
constexpr n2io::UnitType shaderIdTable = 29u;
constexpr n2io::UnitType meshShaderAssignment = 30u;

// Advanced-solver units.
constexpr n2io::UnitType twistIdTable = 31u;
constexpr n2io::UnitType swingIdTable = 32u;
constexpr n2io::UnitType rbfControlIdTable = 33u;
constexpr n2io::UnitType rbfPoseIdTable = 34u;
constexpr n2io::UnitType rbfSolverIdTable = 35u;
constexpr n2io::UnitType mlControlIdTable = 36u;
constexpr n2io::UnitType mlNetwork = 37u;
constexpr n2io::UnitType mlGather = 38u;
constexpr n2io::UnitType mlWeightedSum = 39u;
constexpr n2io::UnitType mlControlScatter = 40u;
constexpr n2io::UnitType meshRegionIdTable = 41u;
constexpr n2io::UnitType mlGraphIdTable = 42u;
constexpr n2io::UnitType mixRegionIdTable = 43u;
constexpr n2io::UnitType skinTransfer = 44u;
constexpr n2io::UnitType mixRegionSetIdTable = 45u;
constexpr n2io::UnitType mlOperationIdTable = 46u;

// The delta groups' identity and input lists; their rows stay in
// deltaBlock.
constexpr n2io::UnitType deltaGroupIdTable = 47u;

constexpr n2io::UnitType expressionPhaseIdTable = 48u;
constexpr n2io::UnitType extensionControlIdTable = 49u;
constexpr n2io::UnitType mlTransformScatter = 50u;

// Rig-global UV set identity table.
constexpr n2io::UnitType uvSetIdTable = 51u;

// The characterisation part forest, its membership rows and its member
// roles.
constexpr n2io::UnitType partIdTable = 52u;
constexpr n2io::UnitType partMembers = 53u;
constexpr n2io::UnitType partMemberRoles = 54u;

// The joint constraints: the weighted transform blend and the aim solve.
constexpr n2io::UnitType transformConstraintIdTable = 55u;
constexpr n2io::UnitType directionConstraintIdTable = 56u;

// The external objects: identities of data living outside DNA3.
constexpr n2io::UnitType externalObjectIdTable = 57u;

// The per-LOD entries of the GUI-to-raw mappings.
constexpr n2io::UnitType guiToRawMapping = 58u;

// The part-type lists and the type and role words they define.
constexpr n2io::UnitType vocabularyIdTable = 59u;
constexpr n2io::UnitType partTypeIdTable = 60u;
constexpr n2io::UnitType partRoleIdTable = 61u;

}  // namespace units

// Multi-fragment aggregator: owns N loaded Fragments addressable by
// (assetId, fragmentId); `detach` releases one as a ScopedPtr, one ends as
// a giver of another DNA's `load` of this one, the rest with `~DNA`. No
// index of ids is built: a cross-fragment
// PersistentId reference resolves through `find(id.assetId(),
// id.fragmentId())` and then the owner's typed table (`has` / `slot`).
//
// No separate const-DNA type: const-ness is per-Fragment via the backing
// (zero-copy buffer loads are ReadOnly; stream loads and authored
// fragments are ReadWrite), and so is the threading contract.
class DNA {
private:
    explicit DNA(MemoryResource* memRes);

public:
    DNA3API static DNA* create(MemoryResource* memRes = nullptr);

    // A DNA of `source`'s fragments in its order. A fragment holding a
    // Mutable backing is the copy `Fragment::create` makes of it; one
    // holding a backing neither Mutable nor Reloadable is a ReadOnly
    // fragment over the same bytes, none copied, under a dispatcher of
    // every extension attached to it: the buffer of the zero-copy load
    // behind it must outlive the returned DNA as it must `source`, which
    // may end first. Null when a fragment's copy is null, a fragment holds
    // a Reloadable backing (its bytes back no second fragment), an attached
    // extension yields no dispatcher or `attach` refuses a member (two of
    // `source` a load left under one identity, or under two databases).
    DNA3API static DNA* create(const DNA& source, MemoryResource* memRes = nullptr);

    // A null instance is a no-op. Destroys every fragment held: MUST NOT
    // be called while a unit of one of them reads Pending.
    DNA3API static void destroy(const DNA* instance);

    // Single-blob flatten of every loaded Fragment's units (one header,
    // one IndexTable, payloads contiguous); reload via `load(stream)`.
    // `filter` restricts written units.
    //
    // Residency and the save/evict exclusion are as for `Fragment::save`,
    // across ALL fragments. NOT atomic on stream-write failure: a mid-write
    // error leaves a partial manifest - durability-sensitive callers write
    // a temp stream and rename on success; the Units the save found Dirty
    // are Dirty again.
    //
    // Canonical cleans every Mutable source fragment it writes from in
    // memory - one the filter drops keeps its changed state - so each then
    // passes validate(Hash) without a reload (presuming a hash-valid
    // source), each fragment's own Canonical side effect, its attached
    // extensions and its Derived Units' eviction included. An
    // extension compacts no twin, so Canonical refuses ImmutableBacking,
    // nothing written, when a fragment with an extension attached has a
    // non-Mutable or Reloadable backing; without one, a merged write
    // (several fragments, or a filter) cleans such a fragment through a
    // Mutable twin whatever its bytes hold - unless the filter keeps no
    // unit of it: nothing of it is written and no unit of it is read - and
    // a lone unfiltered fragment saves as `Fragment::save` does.
    // Verbatim copies entries and payloads as stored (sources untouched,
    // the extensions unused; stale hashes and runtime flags persist into the
    // blob) and refuses a non-null `filter` and Reloadable sources with
    // InvalidSavePolicy. The merged manifest is freshly built either way,
    // so its manifestHash is always computed.
    //
    // Collision, nothing written and no fragment cleaned, where the blob
    // would name one partition twice, a manifest every load refuses: two
    // fragments under one (assetId, fragmentId) with a unit of each
    // written. A unit kept under the pair writes the Required units of
    // every fragment under it; under a `filter` shedding the
    // pair whole the pair refuses nothing. Checked behind a null stream's
    // NullArgument and Verbatim's InvalidSavePolicy, ahead of every other
    // refusal.
    //
    // One image holds one file version: fragments at different file
    // versions refuse MixedFileVersions whatever `filter` keeps, nothing
    // written and no fragment cleaned. An empty aggregate saves a header
    // at `FileVersion::latest`.
    //
    // `filter` answering over a statement a fragment does not hold, or a
    // source holding a unit the filter keeps that is not Ready, refuses
    // UnitNotResident, nothing written, ahead of any clean or compact: no
    // fragment changes.
    //
    // Returns Result{Ok, bytesWritten}; failure carries `data` 0.
    DNA3API Result save(BoundedIOStream* stream,
                        SavePolicy policy = SavePolicy::Canonical,
                        const n2io::ImageFilter* filter = nullptr);

    // The save of a const DNA: the one above wherever it writes into no
    // fragment - Verbatim, and Canonical where no fragment's backing is
    // Mutable. Canonical over a Mutable fragment, which it would clean,
    // refuses InvalidSavePolicy behind a null stream's NullArgument.
    DNA3API Result save(BoundedIOStream* stream, SavePolicy policy, const n2io::ImageFilter* filter = nullptr) const;

    // Every load of a blob - the stream, buffer and manifest overloads -
    // runs the Header + IndexTable gates (the eager
    // stream load adds Fragment::load's ordinal-counter gate), so a
    // passing blob cannot drive OOB access through the manifest; the
    // deferred gates (UnitLayout, Padding, Hash) scale with Unit content and would
    // defeat lazy streaming. A second identity record of one partition in
    // the manifest - a version twin of its FragmentMetadataUnit at id 0 - is
    // a second partition of that identity: Collision in each of them,
    // nothing created, whatever `filter` sheds. Fragment::load's TRUST
    // BOUNDARY applies per partition: on untrusted bytes run
    // `validate(Structural)` before the first typed
    // read, in-place mutation or Canonical save. A blob whose header's file
    // version is above `FileVersion::latest` that passes every refusal of
    // its overload attaches its fragments as stored and answers
    // NewerFileVersion, `data` = that file version.

    // Eager load into one Mutable Fragment per (assetId, fragmentId)
    // partition; the stream is fully consumed, nothing retained. Resulting
    // Fragments are NOT Reloadable - the manifest overload streams.
    //
    // Atomic: a partition colliding with a loaded (assetId, fragmentId)
    // refuses without modifying this DNA. `filter` restricts kept units; a
    // partition none of whose units (its Required ones included) passes is
    // not materialized. A partition's units are kept by the statement of
    // its own Descriptor, read with its Required units ahead of them. The
    // fragments this call creates carry no
    // extension, so the ordinal-counter gate is the base schema's; wrap
    // them afterwards and `validate(OrdinalCounters)` gates their
    // extension tables. `data` = the compacted
    // partitions' total; failure carries NullArgument / InvalidHeader (not
    // this build's DNA3, or a caller `buffer` / `manifest` not aligned to
    // alignof(n2io::ImageHeader)) / CorruptManifest / LoadFailed /
    // IncompatibleDatabase / Collision / UnitNotResident /
    // OrdinalCounterBehind / CorruptUnit / UnknownUnit. Invalidates any
    // `fragments()` view.
    DNA3API Result load(BoundedIOStream* stream, const n2io::ImageFilter* filter = nullptr);

    // Zero-copy load: one ReadOnly Fragment per partition over the shared
    // buffer, which must outlive every Fragment it backs, unchanged
    // (`detach` lets a Fragment outlive this DNA, and `create` over this
    // DNA makes fragments over the same buffer). Repeated calls with
    // different buffers compose into one aggregate. Atomic per call;
    // `data` = `size`,
    // the one view every partition of this call shares, counted once.
    // Invalidates any `fragments()` view.
    //
    // No filter - the IndexTable is taken as-is; wrap the buffer in a
    // BoundedIOStream and use `load(stream, filter)` to drop units.
    DNA3API Result load(const char* buffer, std::size_t size);

    // Streaming load: `manifest` carries the already-fetched header +
    // IndexTable bytes, `source` supplies per-Unit byte ranges materialized
    // lazily via `Fragment::fetch`, but for a unit of a Required type that
    // the `manifestSize` bytes hold whole, Ready when the load returns and
    // read from `source` never. n2io NEVER reads `source`
    // synchronously - a cold slot reads nullptr until pre-fetched.
    //
    // `manifestSize` must cover the full manifest extent (header +
    // IndexTable + numIndices * sizeof(Index) + padding); too small =
    // CorruptManifest. `manifest` is read where it lies and must stay
    // unchanged until the call returns - by `filter` and `source`, which
    // the load calls, too: what the load reads of bytes changed behind its
    // gates is undefined. Each fragment keeps a header, an IndexTable and
    // its partition's kept entries of its own, so the bytes may be released
    // after the call;
    // `source` is non-owning and must outlive each Fragment created
    // (`detach` lets a Fragment outlive this DNA); it, `completionMutex`
    // and this DNA's MemoryResource are shared by every Fragment created.
    // The no-op default `completionMutex` holds only while `source` fires
    // callbacks on the thread owning each fragment then; one firing on
    // another thread needs a real lock, or its completions race the
    // owners' fetch and evict.
    // `data` = the sum of Fragment::load's over the fragments created;
    // extents whose sum passes `data`'s range refuse LoadFailed. Atomic per
    // call. Invalidates any `fragments()` view.
    DNA3API Result load(const char* manifest,
                        std::size_t manifestSize,
                        n2io::RangedByteSource* source,
                        const n2io::ImageFilter* filter = nullptr,
                        n2io::Mutex completionMutex = {});

    // Fragment::load(Fragment*) over a set: every fragment of `source`
    // holding a Mutable backing - a giver - gives what it holds to the
    // fragment `find` answers here for its (assetId, fragmentId), as that
    // verb gives a source to a backed fragment: through the load gates and
    // the ordinal-counter gate, under the receiver's attached extensions,
    // the receiver keeping its image object and adopting the giver's
    // databaseId. All or none: every pair passes the refusals that read no
    // byte before the first loads, and a pair the gates refuse restores
    // each receiver loaded ahead of it; every receiver's image as before
    // its load is held until the last pair has loaded, beside the givers'
    // images. A giver leaves `source` and ends once every pair loaded - it
    // would stand there never-backed, under no identity - and every
    // pointer, view and Buffer onto it is void; a fragment of `source` on
    // another backing stays in it, the order kept. Where
    // Fragment::load(Fragment*) refuses a source under any dispatcher - its
    // source lives on as a shell under them -, a giver keeps the
    // dispatchers it owns, those `create` over a source installs, which
    // end with it; it carries no wrapper, which would outlive it. The
    // givers' databaseId is checked against this DNA's first fragment's, as
    // `attach` checks a fragment's: givers of another are taken only as a
    // set of one databaseId over every fragment here.
    // NullArgument; LoadFailed where `source` is this DNA; then the first
    // refusing pair in `source`'s order answers, the refusals that read no
    // byte ahead of every load: LoadFailed where a giver has no fragment
    // of its identity here, shares it with a giver ahead of it, carries a
    // wrapper, or an extension declaring a unit none attached to its
    // receiver declares; ImmutableBacking where its receiver holds no
    // Mutable backing; behind every pair's, IncompatibleDatabase where two
    // givers differ in databaseId, or the givers' is not this DNA's first
    // fragment's and a fragment here has no giver; LoadFailed,
    // OrdinalCounterBehind, CorruptUnit or UnknownUnit as
    // Fragment::load(Fragment*) answers a backed fragment.
    // A refusal leaves both DNAs' fragments, bytes and identities as before
    // the call, each restored receiver's generation advanced as a refused
    // stream load leaves it. Ok carries `data` = the fragments that moved.
    // A moved image off `FileVersion::latest` moves every giver still, and
    // the set answers one notice whatever its members' file versions:
    // NewerFileVersion, `data` = the highest, where any is above;
    // OlderFileVersion, `data` = the lowest, where none is above and any is
    // below. No UnitLayout, Padding or Hash tier runs; the
    // ordinal-counter gate above does. Invalidates any `fragments()` view
    // of `source`, none of this DNA.
    DNA3API Result load(DNA* source);

    // Fragment::validate, `filter` handed to it, over every loaded
    // Fragment whose partition a load through `filter` materializes (null:
    // every one); first failure short-circuits.
    DNA3API Result validate(ValidationTier tiers = ValidationTier::All, const n2io::ImageFilter* filter = nullptr) const;

    // Convert every Fragment to `target`, each through its base schema and
    // its attached extensions. `target` is checked ahead of the Fragments:
    // one Fragment::convert refuses answers ConversionFailed, an aggregator
    // holding no Fragment included. Atomic across all Fragments AND all
    // extensions; any non-Mutable Fragment yields ConversionFailed with the
    // aggregator unchanged.
    DNA3API Result convert(FileVersion target);

    // The unfiltered Canonical save's side effect: Fragment::clean over
    // every Mutable Fragment. A non-cleanable fragment is skipped, not an error, unless
    // an extension is attached to it: then ImmutableBacking, nothing
    // mutated.
    // `data` = total bytes reclaimed.
    DNA3API Result clean();

    // Fragment::compact over every Fragment; `data` = total bytes
    // reclaimed, `info` summed over them; a Fragment's refusal zeroes
    // `info`.
    DNA3API Result compact(CompactInfo* info = nullptr);

    // Adopt a caller-owned Fragment. Two rejections, both leaving the
    // caller's ScopedPtr untouched (remap and retry):
    //   - IncompatibleDatabase - databaseId differs from the aggregator's
    //     (its first fragment's).
    //   - Collision - (assetId, fragmentId) already loaded.
    //
    // Success invalidates any `fragments()` view; rejections leave it
    // valid.
    DNA3API Result attach(ScopedPtr<Fragment, FactoryDestroy<Fragment>>&& fragment);

    // Release the Fragment at (assetId, fragmentId) as a ScopedPtr (empty
    // if none). Cross-fragment references into it report `has(k) ==
    // false` until it is reattached. A hit invalidates any `fragments()`
    // view.
    DNA3API ScopedPtr<Fragment, FactoryDestroy<Fragment>> detach(n2io::AssetId assetId, n2io::FragmentId fragmentId);

    // Invalidated by `load` - of a blob, or of this DNA as another's
    // `source` - / `attach` / `detach` / `~DNA()`.
    DNA3API av::ArrayView<Fragment*> fragments();
    DNA3API av::ArrayView<const Fragment* const> fragments() const;

    // nullptr if none.
    DNA3API Fragment* find(n2io::AssetId assetId, n2io::FragmentId fragmentId);
    DNA3API const Fragment* find(n2io::AssetId assetId, n2io::FragmentId fragmentId) const;

    // Resolve ONE fragment per `policy` among those carrying the
    // `(type, id)` Unit, then read through its typed accessors - no
    // union/flatten across fragments. nullptr with no match, and for a
    // `policy` that is no enumerator.
    //
    //   const auto* frag = dna.resolve(dna3::units::jointIdTable, unitId);
    //   if (frag != nullptr) { auto ids = frag->joints(unitId).ids(); ... }
    DNA3API const Fragment* resolve(n2io::UnitType type, n2io::UnitId id, ResolvePolicy policy = ResolvePolicy::FindFirst) const;

private:
    struct Impl;
    ScopedPtr<Impl, PolyAllocatorDestroy<Impl>> pImpl;
};

}  // namespace dna3

namespace pma {

template<>
struct DefaultInstanceCreator<dna3::DNA> {
    using type = FactoryCreate<dna3::DNA>;
};

template<>
struct DefaultInstanceDestroyer<dna3::DNA> {
    using type = FactoryDestroy<dna3::DNA>;
};

}  // namespace pma
