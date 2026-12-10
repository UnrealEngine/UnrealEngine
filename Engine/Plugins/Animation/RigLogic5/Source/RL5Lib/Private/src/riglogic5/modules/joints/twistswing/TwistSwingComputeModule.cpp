// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/modules/joints/twistswing/TwistSwingComputeModule.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/compiledunits/CompiledTables.h"
#include "riglogic5/compiledunits/CompiledTwistSwingUnit.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingComputeState.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingKernels.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingLocalJacobian.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingSource.h"
#include "riglogic5/riglogic/RigInstance.h"
#include "riglogic5/sources/ResidentUnits.h"
#include "riglogic5/system/simd/LaneWidths.h"

#include <dna3/DNA.h>
#include <dna3/LODSets.h>
#include <dna3/Types.h>
#include <dna3/Views.h>
#include <n2io/Macros.h>
#include <n2io/TypeDefs.h>
#include <tdm/BasisMap.h>
#include <tdm/Types.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace rl5 {

namespace {

// The sequence and unit are read under Euler rotation only, whatever the rows store, so the
// Configuration decides whether a descriptor outside its enums is read (DNA3's
// RotationConventionInvalid judges it only on a fragment storing Euler rows); an unauthored
// descriptor reads Invalid, and an Euler rig whose angles have no unit is refused rather than
// defaulted.
Result conventionOf(const Fragment& fragment, RotationType rotationType, EulerConvention* convention) {
    const auto descriptor = fragment.descriptor();
    const dna3::RotationMeasure unit = descriptor.rotationMeasure();
    *convention =
        EulerConvention{descriptor.rotationSequence(), descriptor.rotationSigns(), unit == dna3::RotationMeasure::Degree};
    if ((rotationType == RotationType::EulerAngles) &&
        (!tdm::rot_seq_valid(convention->sequence) ||
         ((unit != dna3::RotationMeasure::Degree) && (unit != dna3::RotationMeasure::Radian)))) {
        return Status::ModuleRefused;
    }
    return Status::Ok;
}

}  // namespace

N2IO_IGNORE_USELESS_CAST_PUSH

namespace twistswing {

template<typename TWeight>
Result listEntries(const TwistSwingSource<TWeight>& source,
                   const Result& verdict,
                   std::uint32_t span,
                   Vector<std::uint32_t>* sourceOf,
                   typename TwistSwingCompiledTables<TWeight>::Lengths* lengths) {
    typename TwistSwingCompiledTables<TWeight>::Lengths listed = *lengths;
    std::uint64_t entries = listed.entries;
    std::uint64_t slots = listed.slots;
    std::uint64_t weights = listed.weights;
    const auto lists = [&source](std::size_t s) {
        return (source.entries[s].driver != PersistentId{}) && (source.entries[s].outputs.length() != 0u);
    };
    std::uint32_t at = 0u;
    for (std::size_t s = 0ul; s < source.entries.size(); ++s) {
        const TwistSwingEntrySource& authored = source.entries[s];
        if (!lists(s)) {
            continue;
        }
        if (!TwistSwingTable<TWeight>::admits(authored.axis)) {
            return Status::ModuleRefused;
        }
        if (!verdict) {
            return verdict;
        }
        // No sum wraps 64 bits: each holds 32 bits before its term, the outputs term holds 32 bits and the slots
        // term, a 32-bit span times at most 2^32, holds 64 bits less 2^32.
        std::uint32_t numOutputs = 0u;
        if (!asLength(authored.outputs.length(), &numOutputs) || !asLength(s, &at)) {
            return Status::ModuleRefused;
        }
        ++entries;
        slots += std::uint64_t{span} * (std::uint64_t{numOutputs} + 1u);
        weights += numOutputs;
        if (!asLength(entries, &listed.entries) || !asLength(slots, &listed.slots) || !asLength(weights, &listed.weights)) {
            return Status::ModuleRefused;
        }
    }
    for (std::size_t s = 0ul; s < source.entries.size(); ++s) {
        if (lists(s) && asLength(s, &at)) {
            sourceOf->push_back(at);
        }
    }
    *lengths = listed;
    return Status::Ok;
}

template Result listEntries<dna3::TwistWeight>(const TwistSwingSource<dna3::TwistWeight>& source,
                                               const Result& verdict,
                                               std::uint32_t span,
                                               Vector<std::uint32_t>* sourceOf,
                                               TwistSwingCompiledTables<dna3::TwistWeight>::Lengths* lengths);
template Result listEntries<float>(const TwistSwingSource<float>& source,
                                   const Result& verdict,
                                   std::uint32_t span,
                                   Vector<std::uint32_t>* sourceOf,
                                   TwistSwingCompiledTables<float>::Lengths* lengths);

}  // namespace twistswing

namespace {

// The entries `sourceOf` lists into the unit's block, each with its slot and weight spans, every slot invalid.
template<class TUnit, typename TWeight>
void fillEntries(const TwistSwingSource<TWeight>& source, ConstArrayView<std::uint32_t> sourceOf, TUnit* unit) {
    const std::uint32_t span = unit->rotationSpan;
    std::uint32_t slots = 0u;
    std::uint32_t weights = 0u;
    for (std::size_t e = 0ul; e < sourceOf.size(); ++e) {
        const TwistSwingEntrySource& authored = source.entries[sourceOf[e]];
        TwistSwingEntry& entry = unit->entries[e];
        entry.axis = authored.axis;
        entry.form = authored.form;
        entry.numOutputs = static_cast<std::uint32_t>(authored.outputs.length());
        entry.driverSlots = slots;
        entry.outputSlots = slots + span;
        entry.outputsFirst = weights;
        for (std::uint32_t i = 0u; i < entry.numOutputs; ++i) {
            unit->weights[weights + i] = source.weights[sourceOf[e]][i];
        }
        slots = entry.outputSlots + span * entry.numOutputs;
        weights += entry.numOutputs;
    }
    std::fill(unit->slots.begin(), unit->slots.end(), kInvalidSlot);
}

constexpr std::uint32_t kNoFirstEntry = 0xFFFFFFFFu;

// The first entry reading a joint and the first writing it.
struct FirstEntries {
    std::uint32_t reader;
    std::uint32_t writer;
};

// The unit's group offsets: `linked[e]` is the first entry a joint links entry e to, e where none, and a group begins
// at entry p where no entry from p on is linked to one ahead of p.
template<typename TWeight>
void formGroups(const TwistSwingSource<TWeight>& source,
                ConstArrayView<std::uint32_t> sourceOf,
                Vector<std::uint32_t>* groupOffsets,
                MemoryResource* memRes) {
    const auto numEntries = static_cast<std::uint32_t>(sourceOf.size());
    UnorderedMap<PersistentId, FirstEntries> firstOf{memRes};
    Vector<std::uint32_t> linked{memRes};
    linked.reserve(numEntries);
    const FirstEntries fresh{kNoFirstEntry, kNoFirstEntry};
    for (std::uint32_t e = 0u; e < numEntries; ++e) {
        const TwistSwingEntrySource& authored = source.entries[sourceOf[e]];
        FirstEntries& driver = firstOf.emplace(authored.driver, fresh).first->second;
        std::uint32_t earliest = std::min(e, driver.writer);
        driver.reader = std::min(driver.reader, e);
        for (n2io::LengthType i = 0u; i < authored.outputs.length(); ++i) {
            FirstEntries& output = firstOf.emplace(authored.outputs[i], fresh).first->second;
            earliest = std::min(earliest, std::min(output.reader, output.writer));
            output.writer = std::min(output.writer, e);
        }
        linked.push_back(earliest);
    }
    groupOffsets->push_back(numEntries);
    std::uint32_t earliest = numEntries;
    for (std::uint32_t p = numEntries; p-- > 0u;) {
        earliest = std::min(earliest, linked[p]);
        if (earliest == p) {
            groupOffsets->push_back(p);
        }
    }
    std::reverse(groupOffsets->begin(), groupOffsets->end());
}

// Declares, once for `lods`, the LODs the unit's chunk states, the Prepare chunk and behind it a chunk per group sized by
// its outputs: `ported(k, first, end)` declares chunk k's reads (the drivers of the entries [first, end)) and writes
// (their outputs), each a rotation span per joint, the writes after the types `writesAfter` names.
template<class TUnit, class TPorted>
Result declareChunks(Ports* ports, LODRange lods, const TUnit& unit, TPorted&& ported) {
    ChunkConfig chunkConfig{lods};
    chunkConfig.type = ChunkType::Prepare;
    Result declared = ports->configure(0u, chunkConfig);
    chunkConfig.type = ChunkType::Compute;
    for (std::uint32_t r = 0u; declared && (r + 1u < unit.numChunks()); ++r) {
        const std::uint32_t k = 1u + r;
        const std::uint32_t first = unit.groupOffsets[r];
        const std::uint32_t end = unit.groupOffsets[r + 1u];
        chunkConfig.size = 0u;
        for (std::uint32_t e = first; e < end; ++e) {
            chunkConfig.size += unit.entries[e].numOutputs;
        }
        declared = ported(k, first, end);
        if (declared) {
            declared = ports->configure(k, chunkConfig);
        }
    }
    return declared;
}

// The chunks of a compile, by the source's joints, landing their slots in the unit's list.
template<class TUnit, typename TWeight>
Result declareObjectChunks(CompileContext* context,
                           const TwistSwingSource<TWeight>& source,
                           ConstArrayView<std::uint32_t> sourceOf,
                           const TransformLayout& layout,
                           TUnit* unit,
                           MemoryResource* memRes) {
    Ports* ports = context->ports();
    const auto attributes = layout.rotationAttributes();
    const std::size_t span = attributes.size();
    Vector<PersistentId> joints{memRes};
    Vector<JointAttribute> perJoint{memRes};
    const auto declare = [&](PersistentId joint) {
        for (std::size_t a = 0ul; a < span; ++a) {
            joints.push_back(joint);
            perJoint.push_back(attributes[a]);
        }
    };
    return declareChunks(ports, context->lods(), *unit, [&](std::uint32_t k, std::uint32_t first, std::uint32_t end) {
        joints.clear();
        perJoint.clear();
        for (std::uint32_t e = first; e < end; ++e) {
            declare(source.entries[sourceOf[e]].driver);
        }
        Result ported = ports->read(k,
                                    AddressSpace::Transform,
                                    ConstArrayView<PersistentId>{joints},
                                    ConstArrayView<JointAttribute>{perJoint});
        if (!ported) {
            return ported;
        }
        joints.clear();
        perJoint.clear();
        for (std::uint32_t e = first; e < end; ++e) {
            const auto outputs = source.entries[sourceOf[e]].outputs;
            for (n2io::LengthType i = 0u; i < outputs.length(); ++i) {
                declare(outputs[i]);
            }
        }
        ported = ports->write(k,
                              AddressSpace::Transform,
                              ConstArrayView<PersistentId>{joints},
                              ConstArrayView<JointAttribute>{perJoint},
                              TwistSwingTable<TWeight>::writesAfter());
        if (!ported) {
            return ported;
        }
        const auto reads = ports->readSlots(k, AddressSpace::Transform);
        const auto writes = ports->writeSlots(k, AddressSpace::Transform);
        std::size_t read = 0ul;
        std::size_t written = 0ul;
        for (std::uint32_t e = first; e < end; ++e) {
            const TwistSwingEntry& entry = unit->entries[e];
            const std::size_t outputSpan = span * entry.numOutputs;
            std::copy(reads.begin() + static_cast<std::ptrdiff_t>(read),
                      reads.begin() + static_cast<std::ptrdiff_t>(read + span),
                      unit->slots.begin() + static_cast<std::ptrdiff_t>(entry.driverSlots));
            std::copy(writes.begin() + static_cast<std::ptrdiff_t>(written),
                      writes.begin() + static_cast<std::ptrdiff_t>(written + outputSpan),
                      unit->slots.begin() + static_cast<std::ptrdiff_t>(entry.outputSlots));
            read += span;
            written += outputSpan;
        }
        return ported;
    });
}

// The chunks of a restore, by the slots of the unit's list a bounds walk passed: each entry's driver span, then its
// outputs' spans.
template<typename TWeight, class TUnit>
Result declareSlotChunks(CompileContext* context, const TUnit& unit, MemoryResource* memRes) {
    Ports* ports = context->ports();
    const std::size_t span = unit.rotationSpan;
    Vector<Slot> reads{memRes};
    Vector<Slot> writes{memRes};
    return declareChunks(ports, context->lods(), unit, [&](std::uint32_t k, std::uint32_t first, std::uint32_t end) {
        reads.clear();
        writes.clear();
        for (std::uint32_t e = first; e < end; ++e) {
            const TwistSwingEntry& entry = unit.entries[e];
            const auto driver = unit.slots.begin() + static_cast<std::ptrdiff_t>(entry.driverSlots);
            const auto outputs = unit.slots.begin() + static_cast<std::ptrdiff_t>(entry.outputSlots);
            reads.insert(reads.end(), driver, driver + static_cast<std::ptrdiff_t>(span));
            writes.insert(writes.end(), outputs, outputs + static_cast<std::ptrdiff_t>(span * entry.numOutputs));
        }
        const Result ported = ports->read(k, AddressSpace::Transform, ConstArrayView<Slot>{reads});
        return ported ? ports->write(k,
                                     AddressSpace::Transform,
                                     ConstArrayView<Slot>{writes},
                                     TwistSwingTable<TWeight>::writesAfter())
                      : ported;
    });
}

N2IO_IGNORE_USELESS_CAST_POP

void evaluateChunk(const TwistSwingKernels& kernels,
                   const TwistComputeUnit& unit,
                   const TwistSwingChunk& chunk,
                   float* transforms,
                   Lane stride,
                   const Lane* lanes,
                   std::size_t numLanes) {
    kernels.twist(unit, chunk, transforms, stride, lanes, numLanes);
}

void evaluateChunk(const TwistSwingKernels& kernels,
                   const SwingComputeUnit& unit,
                   const TwistSwingChunk& chunk,
                   float* transforms,
                   Lane stride,
                   const Lane* lanes,
                   std::size_t numLanes) {
    kernels.swing(unit, chunk, transforms, stride, lanes, numLanes);
}

}  // namespace

template<class TUnit>
TwistSwingComputeModule<TUnit>::TwistSwingComputeModule(const Configuration& config_) :
    config{config_},
    transformLayout{config_},
    features{featuresOf(config_.cpu)} {
}

template<class TUnit>
ComputeUnit* TwistSwingComputeModule<TUnit>::createUnit(MemoryResource* memRes) const {
    return PolyAllocator<TUnit>{memRes}.newObject(memRes);
}

template<class TUnit>
void TwistSwingComputeModule<TUnit>::destroyUnit(ComputeUnit* unit, MemoryResource* memRes) const {
    PolyAllocator<TUnit>{memRes}.deleteObject(static_cast<TUnit*>(unit));
}

template<class TUnit>
ComputeState* TwistSwingComputeModule<TUnit>::createState(const ComputeUnit* unit,
                                                          Lane numLanes,
                                                          std::uint32_t /*unused*/,
                                                          MemoryResource* memRes) const {
    return createLaneListsState<TwistSwingComputeState>(numLanes,
                                                        kListEveryLane,
                                                        memRes,
                                                        *static_cast<const TUnit*>(unit),
                                                        numLanes,
                                                        memRes);
}

template<class TUnit>
void TwistSwingComputeModule<TUnit>::destroyState(ComputeState* state, MemoryResource* memRes) const {
    PolyAllocator<TwistSwingComputeState>{memRes}.deleteObject(static_cast<TwistSwingComputeState*>(state));
}

template<class TUnit>
ModuleMetadata TwistSwingComputeModule<TUnit>::metadata() const {
    static constexpr UnitType kUnitTypes[] = {TwistSwingTable<typename TUnit::Weight>::unitType};
    return ModuleMetadata{ConstArrayView<UnitType>{kUnitTypes, 1ul},
                          TwistSwingTable<typename TUnit::Weight>::compiledUnitType,
                          1u,
                          0u};
}

template<class TUnit>
Result TwistSwingComputeModule<TUnit>::compile(CompileContext* context, ComputeUnit* unit) const {
    auto* target = static_cast<TUnit*>(unit);
    const Result compiled = compileTables(context, target);
    const Result formed = makeView(target);
    return compiled ? formed : compiled;
}

template<class TUnit>
Result TwistSwingComputeModule<TUnit>::compileTables(CompileContext* context, TUnit* target) const {
    const Fragment& fragment = context->fragment();
    const n2io::UnitId unitId = context->unitId();
    using TWeight = typename TUnit::Weight;
    MemoryResource* memRes = target->memRes;
    target->unit = unitId;
    // One past the last rig LOD the unit is evaluated at: at most the rig's number of LODs, which DNA3 holds to kMaxNumLODs.
    static_assert(dna3::kMaxNumLODs < std::numeric_limits<std::uint16_t>::max(), "the number of LODs is kept in 16 bits");
    target->numLODs = static_cast<std::uint16_t>(context->metadata().numLODs);
    target->rotationType = transformLayout.rotationType;
    target->rotationSpan = transformLayout.rotationSpan;
    TwistSwingSource<TWeight> source{memRes};
    const Result read = source.read(fragment, CompileContextAccess::units(*context), unitId);
    if (!read) {
        return read;
    }
    const Result convention = conventionOf(fragment, config.rotationType, &target->convention);
    // Made while no block is held, so Ok and viewing nothing: it forms the kernel table the refusal below reads.
    static_cast<void>(makeView(target));
    const Result notSupported{Status::RotationSequenceNotSupported, static_cast<std::size_t>(target->convention.sequence)};
    const Result verdict = !convention ? convention : ((target->kernels.twist == nullptr) ? notSupported : Result{});
    Vector<std::uint32_t> sourceOf{memRes};
    typename TwistSwingCompiledTables<TWeight>::Lengths lengths{};
    const Result listed = twistswing::listEntries(source, verdict, target->rotationSpan, &sourceOf, &lengths);
    if (!listed) {
        return listed;
    }
    if (lengths.entries == 0u) {
        return Status::Ok;
    }
    const ConstArrayView<std::uint32_t> entries{sourceOf};
    Vector<std::uint32_t> groupOffsets{memRes};
    formGroups(source, entries, &groupOffsets, memRes);
    const Result allocated =
        asLength(groupOffsets.size(), &lengths.groupOffsets) ? target->allocate(memRes, lengths) : Result{Status::ModuleRefused};
    if (!allocated) {
        return allocated;
    }
    fillEntries(source, entries, target);
    std::copy(groupOffsets.begin(), groupOffsets.end(), target->groupOffsets.begin());
    return declareObjectChunks(context, source, entries, transformLayout, target, memRes);
}

template<class TUnit>
Result TwistSwingComputeModule<TUnit>::dump(const ComputeUnit* unit,
                                            const Ports& ports,
                                            Fragment* fragment,
                                            n2io::UnitId unitId) const {
    using TWeight = typename TUnit::Weight;
    if (fragment == nullptr) {
        return Status::NullArgument;
    }
    const auto& source = *static_cast<const TUnit*>(unit);
    const LODRange span = spanOf(setAt(lodSetsOf(*fragment), unitId));
    bool declaredAgain = (ports.chunks() == source.numChunks());
    for (std::uint32_t k = 0u; declaredAgain && (k < ports.chunks()); ++k) {
        const LODRange lods = ports.configuration(k).lods;
        declaredAgain = (lods.first == span.first) && (lods.end == span.end);
    }
    const bool dumped =
        declaredAgain && (impl::dumpCompiledTables<format::CompiledTwistSwingUnit<TWeight>>(dna3::ext::image(fragment),
                                                                                            unitId,
                                                                                            source,
                                                                                            ports,
                                                                                            {},
                                                                                            FloatingPointType::Float,
                                                                                            source.memRes) != nullptr);
    return dumped ? Result{Status::Ok} : Result{Status::ModuleRefused, TwistSwingTable<TWeight>::unitType};
}

template<class TUnit>
Result TwistSwingComputeModule<TUnit>::restore(CompileContext* context, ComputeUnit* unit) const {
    using TWeight = typename TUnit::Weight;
    using Unit = format::CompiledTwistSwingUnit<TWeight>;
    auto* target = static_cast<TUnit*>(unit);
    const n2io::UnitId unitId = context->unitId();
    const Result refused{Status::ModuleRefused, TwistSwingTable<TWeight>::unitType};
    impl::CompiledArrays arrays;
    if (!impl::readCompiledArrays<Unit>(impl::compiledUnitBytes<Unit>(context->fragment(), unitId), &arrays)) {
        return refused;
    }
    using Fields = n2io::Reflect<Unit>;
    const typename TwistSwingCompiledTables<TWeight>::Lengths lengths{arrays.lengthOf<Unit, typename Fields::Entries>(),
                                                                      arrays.lengthOf<Unit, typename Fields::GroupOffsets>(),
                                                                      arrays.lengthOf<Unit, typename Fields::Weights>(),
                                                                      arrays.lengthOf<Unit, typename Fields::Slots>()};
    const Result restored =
        impl::restoreCompiledTables(arrays, lengths, context->ports(), target, {}, FloatingPointType::Float, target->memRes);
    if (!restored) {
        return (restored.status == Status::NotResident) ? restored : refused;
    }
    if (!target->bounded(transformLayout.rotationSpan)) {
        return refused;
    }
    target->unit = unitId;
    target->numLODs = static_cast<std::uint16_t>(context->metadata().numLODs);
    target->rotationType = transformLayout.rotationType;
    target->rotationSpan = transformLayout.rotationSpan;
    const Result convention = conventionOf(context->fragment(), config.rotationType, &target->convention);
    const Result formed = makeView(target);
    if (!convention || !formed || (target->kernels.twist == nullptr)) {
        return refused;
    }
    return declareSlotChunks<TWeight>(context, *target, target->memRes);
}

template<class TUnit>
Result TwistSwingComputeModule<TUnit>::makeView(TUnit* unit) const {
    unit->angleScale = unit->convention.degrees ? static_cast<float>(tdm::pi() / 180.0) : 1.0f;
    unit->unitScale = unit->convention.degrees ? static_cast<float>(180.0 / tdm::pi()) : 1.0f;
    unit->kernels = twistSwingKernels(features, config.rotationType, unit->convention.sequence);
    return unit->view();
}

template<class TUnit>
void TwistSwingComputeModule<TUnit>::evaluate(const ComputeUnit* unit,
                                              ComputePoolState* pool,
                                              ComputeState* state,
                                              const Chunk& chunk) const {
    RigInstance* instance = pool->instance();
    const auto& target = *static_cast<const TUnit*>(unit);
    const std::uint32_t numChunks = target.numChunks();
    if ((chunk.begin >= numChunks) || (chunk.end <= chunk.begin)) {
        return;
    }
    const std::uint32_t begin = chunk.begin;
    const std::uint32_t end = std::min(chunk.end, numChunks);
    ChunkLaneLists* laneLists = laneListsOf(state);
    if (begin == 0u) {
        partitionLanes(instance, chunk.lod, pool->lod(0u), &kListEveryLane, laneLists);
    }
    const LaneLists& lists = listsAt(laneLists, chunk.lod, pool->lod(0u));
    evaluateChunk(target.kernels,
                  target,
                  target.entriesOf(begin, end),
                  instance->values(AddressSpace::Transform).data(),
                  instance->laneStride(),
                  lists.laneList,
                  lists.listed);
}

template<class TUnit>
LocalJacobian* TwistSwingComputeModule<TUnit>::createLocalJacobian(const ComputeUnit* /*unused*/, MemoryResource* memRes) const {
    PolyAllocator<TwistSwingLocalJacobian> alloc{memRes};
    return alloc.newObject(armOf(features,
                                 twistswing::jacobianKernelsPrecise(transformLayout.rotationType),
                                 twistswing::jacobianKernelsFast(transformLayout.rotationType)),
                           alloc.getMemoryResource());
}

template<class TUnit>
void TwistSwingComputeModule<TUnit>::destroyLocalJacobian(LocalJacobian* jacobian, MemoryResource* memRes) const {
    PolyAllocator<TwistSwingLocalJacobian>{memRes}.deleteObject(static_cast<TwistSwingLocalJacobian*>(jacobian));
}

template class TwistSwingComputeModule<TwistComputeUnit>;
template class TwistSwingComputeModule<SwingComputeUnit>;

}  // namespace rl5
