// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/modules/ml/MLSource.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/ml/MLComputeUnit.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/riglogic/Slots.h"
#include "riglogic5/sources/IdTables.h"
#include "riglogic5/sources/PortObjects.h"
#include "riglogic5/sources/ResidentUnits.h"
#include "riglogic5/types/Aliases.h"
#include "riglogic5/types/PaddedBlockView.h"

#include <dna3/DNA.h>
#include <dna3/LODSets.h>
#include <dna3/Views.h>
#include <dna3/types/Objects.h>
#include <n2io/Macros.h>
#include <n2io/TypeDefs.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace rl5 {

N2IO_IGNORE_USELESS_CAST_PUSH

namespace {

// The first entry of a dependency list naming an operation; null where none does.
PersistentId firstNamedDependency(n2io::Buffer<const PersistentId> list) {
    for (n2io::LengthType k = 0u; k < list.length(); ++k) {
        if (list[k] != PersistentId{}) {
            return list[k];
        }
    }
    return PersistentId{};
}

class CoarserOperations;

// The configuration row that counts for each operation of the unit `unit`, with its output width: the one
// decision a Source's records (MLSource::read), the reserve's widths (ml::operationWidths) and what a finer compile
// reads of the unit (readOperations) are read from, so none takes another row of one operation. The row that counts
// is the last row of the unit's Gather, Network and WeightedSum tables naming an operation of the unit's operation
// table, the gathers, the networks, then the sums (a valid operation is named by one row; more are dna3algo's
// finding), and it counts for an operation of its own type alone. Widths: a Gather's inputs, a Network's last
// layer's outputs, a WeightedSum's first named dependency's, an operation of the unit's or, where the unit's table
// holds none of that id, a coarser unit's as `coarser` finds it (zero when it names none, when no unit holds it or
// when the chain of first named dependencies cycles, dna3algo's MLOperationDependencyCycle); `status` what `coarser`
// reports where it finds none: Ok, NotResident (it waits) or ModuleRefused (a coarser read refused). An operation
// without a row that counts reads as zero.
struct ProducerWidths {
    struct Row {
        dna3::MLOperationType type;
        n2io::LengthType row;
        std::uint32_t width;
    };

    UnorderedMap<PersistentId, Row> rows;
    Status status;

    ProducerWidths(const Fragment& fragment, n2io::UnitId unit, CoarserOperations* coarser, MemoryResource* memRes);

    // A sum's width, settled once over the sums `named`: the chain of first named dependencies followed to a width
    // or back into the chain; every sum on the way takes the same width.
    void settleSums(const Fragment& fragment,
                    n2io::UnitId unit,
                    ConstArrayView<PersistentId> named,
                    CoarserOperations* coarser,
                    MemoryResource* memRes);

    // The width a chain reaches at `dependency`, no sum of the unit: its row's, none for an operation of the unit
    // without one, else the coarser operation's.
    std::uint32_t widthOutsideSums(PersistentId dependency,
                                   n2io::Buffer<const PersistentId> ids,
                                   n2io::UnitId unit,
                                   CoarserOperations* coarser);

    // The row that counts for `operation`, an operation of `type`; null when none does.
    const Row* rowOf(PersistentId operation, dna3::MLOperationType type) const {
        const auto found = rows.find(operation);
        return ((found == rows.end()) || (found->second.type != type)) ? nullptr : &found->second;
    }

    // The width of `operation`, an operation of `type`.
    std::uint32_t of(PersistentId operation, dna3::MLOperationType type) const {
        const Row* row = rowOf(operation, type);
        return (row == nullptr) ? 0u : row->width;
    }
};

// An operation of a coarser unit as a finer compile takes it, `width` zero where no unit holds it: of a unit that keeps,
// its entry `entry` in `kept`; of one read from its unit `unit`, its row there, `kept` null.
struct HeldOperation {
    dna3::MLOperationType type;
    std::uint32_t width;
    n2io::UnitId unit;
    const MLOperationUnit* kept;
    const MLOperationLists* entry;
    n2io::LengthType row;
};

// The row of the operation at `slot` of the unit's table that a finer compile reads, null where it produces none.
const ProducerWidths::Row* producingRow(n2io::Buffer<const PersistentId> ids,
                                        n2io::Buffer<const dna3::MLOperationType> types,
                                        const ProducerWidths& producers,
                                        n2io::LengthType slot) {
    if ((slot >= ids.length()) || (slot >= types.length())) {
        return nullptr;
    }
    const dna3::MLOperationType type = types[slot];
    const bool produces = (type == dna3::MLOperationType::Gather) || (type == dna3::MLOperationType::Network) ||
                          (type == dna3::MLOperationType::WeightedSum);
    const ProducerWidths::Row* row = produces ? producers.rowOf(ids[slot], type) : nullptr;
    return ((ids[slot] == PersistentId{}) || (row == nullptr) || (row->width == 0u)) ? nullptr : row;
}

// Whether `object` is of a fragment the reservation of `ports` waits for.
bool pendingObject(const Ports& ports, PersistentId object) {
    const CompileFrame* reserved = PortsAccess::frame(ports);
    const FragmentKey of{object.assetId(), object.fragmentId()};
    return (reserved != nullptr) &&
           std::any_of(reserved->pending.begin(), reserved->pending.end(), [of](FragmentKey key) { return key == of; });
}

// The slots `ports` holds of a Gather's `objects` in `space` appended to `slots`, a null input kInvalidSlot: Ok; else
// NotResident where an object without one is of a pending fragment, ModuleRefused where none such is but one has none.
Status appendSlots(const Ports& ports,
                   AddressSpace space,
                   n2io::Buffer<const PersistentId> objects,
                   bool nullsNamed,
                   Vector<Slot>* slots) {
    Status status = Status::Ok;
    for (n2io::LengthType k = 0u; k < objects.length(); ++k) {
        const PersistentId object = objects[k];
        const Slot slot = (nullsNamed && (object == PersistentId{})) ? kInvalidSlot : ports.slotOf(space, object);
        if ((slot == kInvalidSlot) && !(nullsNamed && (object == PersistentId{}))) {
            if (pendingObject(ports, object)) {
                return Status::NotResident;
            }
            status = Status::ModuleRefused;
        }
        slots->push_back(slot);
    }
    return status;
}

// Captures into `captured`, which holds nothing yet, the operations of the operation table unit `unit` as a finer
// compile reads them, from the rows `producers` counts, a Gather's inputs and regions as the slots `ports` holds of them.
// Ok with nothing captured where a width, or the inputs or the regions of the kept Gathers in all, pass what a 16-bit
// field holds, or where a Gather names an object of no slot of no pending fragment: the unit keeps nothing and a finer
// compile reads it from its unit. NotResident, nothing captured, where an object of a pending fragment holds no slot yet.
Status readOperations(const Fragment& fragment,
                      const ProducerWidths& producers,
                      const Ports& ports,
                      n2io::UnitId unit,
                      Captured<MLOperationUnit>* captured,
                      MemoryResource* memRes) {
    const auto view = fragment.mlOperations(unit);
    const auto ids = view.ids();
    const auto types = view.types();
    const auto regions = view.meshRegionIds();
    const auto gathers = fragment.mlGathers(unit).gathers();
    const n2io::LengthType numEntries = std::min(ids.length(), types.length());
    // The kept operations' table slots, and per Gather its inputs, then its regions, from its offset in `slots`.
    Vector<n2io::LengthType> kept{memRes};
    Vector<std::uint32_t> offsets{memRes};
    Vector<Slot> slots{memRes};
    std::uint64_t numInputs = 0u;
    std::uint64_t numRegions = 0u;
    bool held = true;
    for (n2io::LengthType slot = 0u; held && (slot < numEntries); ++slot) {
        const ProducerWidths::Row* row = producingRow(ids, types, producers, slot);
        if (row == nullptr) {
            continue;
        }
        const auto offset = static_cast<std::uint32_t>(slots.size());
        if (types[slot] == dna3::MLOperationType::Gather) {
            const auto inputs = gathers[row->row].inputControlIds();
            const auto named = (slot < regions.length()) ? regions[slot] : n2io::Buffer<const PersistentId>{};
            Status status = appendSlots(ports, AddressSpace::Control, inputs, true, &slots);
            if (status != Status::NotResident) {
                const Status masks = appendSlots(ports, AddressSpace::Mask, named, false, &slots);
                status = (masks == Status::Ok) ? status : masks;
            }
            if (status == Status::NotResident) {
                return status;
            }
            if (status != Status::Ok) {
                return Status::Ok;
            }
            numInputs += inputs.length();
            numRegions += named.length();
        }
        held = (row->width <= 0xFFFFu);
        kept.push_back(slot);
        offsets.push_back(offset);
    }
    if (!held || (numInputs > 0xFFFFu) || (numRegions > 0xFFFFu)) {
        return Status::Ok;
    }
    const MLOperationUnit::Lengths lengths{static_cast<std::uint32_t>(kept.size()),
                                           static_cast<std::uint16_t>(numInputs),
                                           static_cast<std::uint16_t>(numRegions)};
    MLOperationUnit* operations = captured->capture(memRes, lengths);
    if (operations == nullptr) {
        return Status::ModuleRefused;
    }
    Vector<std::uint32_t> order{memRes};
    for (std::uint32_t k = 0u; k < kept.size(); ++k) {
        order.push_back(k);
    }
    std::stable_sort(order.begin(), order.end(), [&ids, &kept](std::uint32_t a, std::uint32_t b) {
        return ids[kept[a]].ordinal() < ids[kept[b]].ordinal();
    });
    std::size_t input = 0ul;
    std::size_t region = 0ul;
    for (std::size_t e = 0ul; e < order.size(); ++e) {
        const n2io::LengthType slot = kept[order[e]];
        const ProducerWidths::Row* row = producingRow(ids, types, producers, slot);
        MLOperationLists entry = ml::zeroed<MLOperationLists>();
        entry.id = ids[slot];
        entry.width = static_cast<std::uint16_t>(row->width);
        entry.type = types[slot];
        if (entry.type == dna3::MLOperationType::Gather) {
            const Slot* gathered = slots.data() + offsets[order[e]];
            const std::size_t numNamed = (slot < regions.length()) ? static_cast<std::size_t>(regions[slot].length()) : 0ul;
            entry.numRegions = static_cast<std::uint16_t>(numNamed);
            std::copy(gathered, gathered + row->width, operations->lists.begin() + input);
            std::copy(gathered + row->width,
                      gathered + row->width + numNamed,
                      operations->lists.begin() + static_cast<std::size_t>(numInputs) + region);
            input += row->width;
            region += numNamed;
        }
        operations->operations[e] = entry;
    }
    return Status::Ok;
}

// The operations of the units at the chunks whose stated set holds every LOD of a compiled one's, each id resolved
// once and only when a lookup reaches it: what the ML unit `published` holds at its id, else the rows of its unit where
// the tables they are read from are loaded.
class CoarserOperations {
public:
    CoarserOperations(const Fragment& fragment,
                      const ResidentUnits& resident,
                      ConstArrayView<const ComputeUnit*> published,
                      MemoryResource* memRes) :
        fragment_{fragment},
        resident_{resident},
        published_{published},
        memRes_{memRes},
        sets{resident.sets()},
        standings{sets.numChunks(), Standing::Unasked, memRes},
        units{sets.numChunks(), nullptr, memRes},
        read{memRes},
        rows{sets.numChunks(), nullptr, memRes} {
        read.reserve(sets.numChunks());
    }

    // The operation `operation` of the unit holding it at another chunk whose stated set holds every LOD of `unit`'s;
    // of width zero where none does, `*status` then raised, never lowered (ModuleRefused over NotResident over Ok), to
    // NotResident where an id it was looked for at is listed and neither kept nor loaded, which may hold it once loaded,
    // else to ModuleRefused where the read of one refused. An operation is stored at one id alone, so an id that waits
    // or refuses holds back none that a coarser id holds.
    HeldOperation find(PersistentId operation, n2io::UnitId unit, Status* status) {
        Status passed = Status::Ok;
        dna3::LODSet own{};
        sets.setOf(unit, &own);
        for (std::size_t id = 0ul; id < standings.size(); ++id) {
            dna3::LODSet set{};
            if ((id == unit) || !(sets.setOf(static_cast<n2io::UnitId>(id), &set) && holdsEvery(set, own))) {
                continue;
            }
            const HeldOperation held = heldAt(static_cast<n2io::UnitId>(id), operation);
            if (held.width != 0u) {
                return held;
            }
            if (standings[id] == Standing::Waits) {
                passed = Status::NotResident;
            } else if ((standings[id] == Standing::Refused) && (passed == Status::Ok)) {
                passed = Status::ModuleRefused;
            }
        }
        if ((passed == Status::ModuleRefused) || (*status == Status::Ok)) {
            *status = passed;
        }
        return HeldOperation{dna3::MLOperationType::Invalid, 0u, 0u, nullptr, nullptr, 0u};
    }

private:
    enum class Standing : std::uint8_t {
        Unasked,
        Held,
        Waits,
        Refused
    };

    HeldOperation heldAt(n2io::UnitId id, PersistentId operation) {
        HeldOperation held{dna3::MLOperationType::Invalid, 0u, id, nullptr, nullptr, 0u};
        resolve(id);
        if (units[id] != nullptr) {
            const MLOperationLists* entry = units[id]->find(operation);
            if (entry != nullptr) {
                held = HeldOperation{entry->type, entry->width, id, units[id], entry, 0u};
            }
        } else if (rows[id] != nullptr) {
            const auto view = fragment_.mlOperations(id);
            const auto ids = view.ids();
            const ProducerWidths::Row* row = producingRow(ids, view.types(), *rows[id], ids.slot(operation));
            if (row != nullptr) {
                held = HeldOperation{row->type, row->width, id, nullptr, nullptr, row->row};
            }
        }
        return held;
    }

    void resolve(n2io::UnitId id) {
        if (standings[id] != Standing::Unasked) {
            return;
        }
        const ConstArrayView<UnitType> sources{kMLOperationWidths.sources, kMLOperationWidths.numSources};
        const MLComputeUnit* kept = publishedAt<MLComputeUnit>(published_, id);
        if (((kept != nullptr) && kept->keeps) || !fragment_.unit(dna3::units::mlOperationIdTable, id)) {
            standings[id] = Standing::Held;
            units[id] = ((kept != nullptr) && kept->keeps) ? &kept->produced : nullptr;
            return;
        }
        if (!resident_.unitsReadable(sources, id)) {
            standings[id] = Standing::Waits;
            return;
        }
        // Refused ahead of the read, which may come back to `id`: a walk that does finds it holding nothing and ends.
        standings[id] = Standing::Refused;
        ProducerWidths producers{fragment_, id, this, memRes_};
        if (producers.status != Status::Ok) {
            standings[id] = (producers.status == Status::NotResident) ? Standing::Waits : Standing::Refused;
            return;
        }
        read.push_back(std::move(producers));
        rows[id] = &read.back();
        standings[id] = Standing::Held;
    }

    const Fragment& fragment_;
    const ResidentUnits& resident_;
    ConstArrayView<const ComputeUnit*> published_;
    MemoryResource* memRes_;
    dna3::LODSets sets;
    Vector<Standing> standings;
    Vector<const MLOperationUnit*> units;
    // The rows of the units read here, at most one an id: reserved whole, so `rows` stay valid.
    Vector<ProducerWidths> read;
    Vector<const ProducerWidths*> rows;
};

// The objects of a compile's reserved slots: the entry of the fragment's id table whose base holds the slot where that
// table is loaded, else the object the rig's slot maps hold there (a scan: a table evicted since its reserve, or an
// object of another fragment); null where none. The last table found is asked first: a Gather's slots mostly lie in one.
class SlotObjects {
public:
    SlotObjects(const Fragment& fragment, const Ports* ports) :
        fragment_{fragment},
        reserved{(ports == nullptr) ? nullptr : PortsAccess::frame(*ports)},
        key{fragment.assetId(), fragment.fragmentId()},
        last{nullptr},
        ids{} {
    }

    PersistentId objectAt(AddressSpace space, Slot slot) {
        if ((reserved == nullptr) || (slot == kInvalidSlot)) {
            return PersistentId{};
        }
        if (!holds(last, space, slot)) {
            last = nullptr;
            for (const SlotBase& base : *reserved->bases) {
                if (holds(&base, space, slot)) {
                    last = &base;
                    ids = idsOf(fragment_, base.kind, base.lod);
                    break;
                }
            }
        }
        const auto at = (last == nullptr) ? n2io::LengthType{0u} : static_cast<n2io::LengthType>(slot - last->base);
        return ((last != nullptr) && (at < ids.length())) ? ids[at] : reserved->slots->objectAt(space, slot);
    }

private:
    bool holds(const SlotBase* base, AddressSpace space, Slot slot) const {
        return (base != nullptr) && (base->fragment == key) && (base->space == space) && (slot >= base->base) &&
               (slot - base->base < base->length);
    }

    const Fragment& fragment_;
    const CompileFrame* reserved;
    FragmentKey key;
    const SlotBase* last;
    n2io::Buffer<const PersistentId> ids;
};

// A coarser Gather's inputs and regions by id, `named` false where a kept slot but a null input's names no object.
struct GatherLists {
    bool named;
    ConstArrayView<PersistentId> inputs;
    ConstArrayView<PersistentId> regions;
};

// Of `held`, a coarser Gather: the views of its unit's columns where read from it, else its kept slots' objects
// written into `ids` from `offset`, the objects of `objects`.
GatherLists gatherListsOf(const Fragment& fragment,
                          const HeldOperation& held,
                          PersistentId operation,
                          SlotObjects* objects,
                          Vector<PersistentId>* ids,
                          std::size_t offset) {
    if (held.kept == nullptr) {
        const auto view = fragment.mlOperations(held.unit);
        const n2io::LengthType slot = view.ids().slot(operation);
        const auto regions = view.meshRegionIds();
        return GatherLists{true,
                           viewOf(fragment.mlGathers(held.unit).gathers()[held.row].inputControlIds()),
                           (slot < regions.length()) ? viewOf(regions[slot]) : ConstArrayView<PersistentId>{}};
    }
    const MLOperationUnit::Lists lists = held.kept->listsOf(*held.entry);
    bool named = true;
    for (std::size_t k = 0ul; k < lists.inputs.size(); ++k) {
        const PersistentId object = objects->objectAt(AddressSpace::Control, lists.inputs[k]);
        named = named && ((object != PersistentId{}) || (lists.inputs[k] == kInvalidSlot));
        (*ids)[offset + k] = object;
    }
    const std::size_t regionsOffset = offset + lists.inputs.size();
    for (std::size_t k = 0ul; k < lists.regions.size(); ++k) {
        const PersistentId object = objects->objectAt(AddressSpace::Mask, lists.regions[k]);
        named = named && (object != PersistentId{});
        (*ids)[regionsOffset + k] = object;
    }
    return GatherLists{named,
                       ConstArrayView<PersistentId>{ids->data() + offset, lists.inputs.size()},
                       ConstArrayView<PersistentId>{ids->data() + regionsOffset, lists.regions.size()}};
}

ProducerWidths::ProducerWidths(const Fragment& fragment, n2io::UnitId unit, CoarserOperations* coarser, MemoryResource* memRes) :
    rows{memRes},
    status{Status::Ok} {
    const auto ids = fragment.mlOperations(unit).ids();
    Vector<PersistentId> named{memRes};
    const auto gathers = fragment.mlGathers(unit).gathers();
    for (n2io::LengthType r = 0u; r < gathers.length(); ++r) {
        const auto row = gathers[r];
        if (ids.slot(row.mlOperationId()) != n2io::kInvalidSlot) {
            rows[row.mlOperationId()] =
                Row{dna3::MLOperationType::Gather, r, static_cast<std::uint32_t>(row.inputControlIds().length())};
        }
    }
    const auto networks = fragment.mlNetworks(unit).networks();
    for (n2io::LengthType r = 0u; r < networks.length(); ++r) {
        const auto row = networks[r];
        const auto layers = row.layers();
        if (ids.slot(row.mlOperationId()) != n2io::kInvalidSlot) {
            rows[row.mlOperationId()] =
                Row{dna3::MLOperationType::Network, r, (layers.length() == 0u) ? 0u : layers[layers.length() - 1u].numOutputs()};
        }
    }
    const auto weightedSums = fragment.mlWeightedSums(unit).weightedSums();
    for (n2io::LengthType r = 0u; r < weightedSums.length(); ++r) {
        const PersistentId sum = weightedSums[r].mlOperationId();
        if (ids.slot(sum) != n2io::kInvalidSlot) {
            rows[sum] = Row{dna3::MLOperationType::WeightedSum, r, 0u};
            named.push_back(sum);
        }
    }
    settleSums(fragment, unit, ConstArrayView<PersistentId>{named}, coarser, memRes);
}

void ProducerWidths::settleSums(const Fragment& fragment,
                                n2io::UnitId unit,
                                ConstArrayView<PersistentId> named,
                                CoarserOperations* coarser,
                                MemoryResource* memRes) {
    const auto ids = fragment.mlOperations(unit).ids();
    const auto dependencies = fragment.mlOperations(unit).dependencyOperationIds();
    // The sums whose row counts and names a dependency, each once, with the first dependency it names and its
    // index by id.
    Vector<Row*> sums{memRes};
    Vector<PersistentId> firstDependencies{memRes};
    UnorderedMap<PersistentId, std::size_t> sumIndex{memRes};
    for (const PersistentId sum : named) {
        Row& counted = rows[sum];
        if ((counted.type != dna3::MLOperationType::WeightedSum) || (sumIndex.find(sum) != sumIndex.end())) {
            continue;
        }
        const n2io::LengthType slot = ids.slot(sum);
        const PersistentId first = (slot >= dependencies.length()) ? PersistentId{} : firstNamedDependency(dependencies[slot]);
        if (first == PersistentId{}) {
            continue;
        }
        sumIndex[sum] = sums.size();
        sums.push_back(&counted);
        firstDependencies.push_back(first);
    }
    Vector<std::uint8_t> settled{sums.size(), std::uint8_t{0u}, memRes};
    Vector<std::size_t> chain{memRes};
    for (std::size_t s = 0ul; s < sums.size(); ++s) {
        if (settled[s] != 0u) {
            continue;
        }
        chain.clear();
        std::uint32_t width = 0u;
        for (std::size_t link = s;;) {
            settled[link] = 1u;
            chain.push_back(link);
            const PersistentId first = firstDependencies[link];
            const auto next = sumIndex.find(first);
            if (next == sumIndex.end()) {
                width = widthOutsideSums(first, ids, unit, coarser);
                break;
            }
            if (settled[next->second] != 0u) {
                width = sums[next->second]->width;
                break;
            }
            link = next->second;
        }
        for (const std::size_t link : chain) {
            sums[link]->width = width;
        }
    }
}

std::uint32_t ProducerWidths::widthOutsideSums(PersistentId dependency,
                                               n2io::Buffer<const PersistentId> ids,
                                               n2io::UnitId unit,
                                               CoarserOperations* coarser) {
    const auto row = rows.find(dependency);
    if (row != rows.end()) {
        return row->second.width;
    }
    if (ids.slot(dependency) != n2io::kInvalidSlot) {
        return 0u;
    }
    return coarser->find(dependency, unit, &status).width;
}

bool namesMeasure(dna3::TranslationMeasure measure) {
    return (measure == dna3::TranslationMeasure::CM) || (measure == dna3::TranslationMeasure::M);
}

bool namesMeasure(dna3::RotationMeasure measure) {
    return (measure == dna3::RotationMeasure::Degree) || (measure == dna3::RotationMeasure::Radian);
}

// The measure a transform scatter's rows are read in: the one its operation names where the operation and the rig each
// name one, else the rig's own, so the rows of an operation naming no measure, and every row of a rig naming none, are
// read as the rig's own numbers. Nothing is judged here: dna3algo::validate reports such an operation
// (MLTransformScatterConventionInvalid) and such a descriptor (TranslationMeasureInvalid, RotationConventionInvalid).
template<typename TMeasure>
TMeasure measureOf(TMeasure operation, TMeasure rig) {
    return (namesMeasure(operation) && namesMeasure(rig)) ? operation : rig;
}

}  // namespace

MLSource::MLSource(MemoryResource* memRes) :
    operations{memRes},
    own{},
    targets{memRes},
    unit{},
    ids{},
    indices{memRes},
    imports{memRes},
    networks{memRes},
    layers{memRes},
    gathers{memRes},
    weightedSums{memRes},
    controlScatters{memRes},
    transformScatters{memRes},
    keptIds{memRes},
    coordinateSystem{},
    rotationSequence{},
    rotationSigns{},
    translationMeasure{},
    rotationMeasure{} {
}

MLSource::~MLSource() = default;

MLOperationUnit MLOperationUnit::layOut(const Lengths& lengths, BlockLayout* layout) {
    MLOperationUnit laid{};
    laid.operations = layout->place<MLOperationLists>(lengths.operations);
    laid.lists = placeLists(lengths, layout);
    return laid;
}

ArrayView<Slot> MLOperationUnit::placeLists(const Lengths& lengths, BlockLayout* layout) {
    ArrayView<Slot> inputs = layout->place<Slot>(lengths.inputs);
    ArrayView<Slot> regions = layout->place<Slot>(lengths.regions);
    return ArrayView<Slot>{(inputs.size() != 0ul) ? inputs.data() : regions.data(), inputs.size() + regions.size()};
}

const MLOperationLists* MLOperationUnit::find(PersistentId operation) const {
    const auto found =
        std::lower_bound(operations.begin(), operations.end(), operation, [](const MLOperationLists& a, PersistentId b) {
            return a.id.ordinal() < b.ordinal();
        });
    return ((found != operations.end()) && (found->id == operation)) ? &*found : nullptr;
}

MLOperationUnit::Lists MLOperationUnit::listsOf(const MLOperationLists& operation) const {
    if (operation.type != dna3::MLOperationType::Gather) {
        return Lists{};
    }
    std::size_t input = 0ul;
    std::size_t region = numInputs();
    for (const MLOperationLists* ahead = operations.data(); ahead != &operation; ++ahead) {
        if (ahead->type == dna3::MLOperationType::Gather) {
            input += ahead->width;
            region += ahead->numRegions;
        }
    }
    return Lists{ConstArrayView<Slot>{lists.data() + input, operation.width},
                 ConstArrayView<Slot>{lists.data() + region, operation.numRegions}};
}

std::size_t MLOperationUnit::numInputs() const {
    std::size_t inputs = 0ul;
    for (const MLOperationLists& op : operations) {
        inputs += (op.type == dna3::MLOperationType::Gather) ? op.width : 0u;
    }
    return inputs;
}

std::size_t MLOperationUnit::bytes() const {
    return (operations.size() * sizeof(MLOperationLists)) + (lists.size() * sizeof(Slot));
}

float MLSource::translationFactor(const TransformScatter& record) const {
    const dna3::TranslationMeasure measure = measureOf(record.translationMeasure, translationMeasure);
    if (measure == translationMeasure) {
        return 1.0f;
    }
    return (measure == dna3::TranslationMeasure::CM) ? 0.01f : 100.0f;
}

float MLSource::eulerFactor(const TransformScatter& record) const {
    const bool degrees = inDegrees(record);
    if (degrees == inDegrees()) {
        return 1.0f;
    }
    return static_cast<float>(degrees ? (tdm::pi() / 180.0) : (180.0 / tdm::pi()));
}

bool MLSource::inDegrees(const TransformScatter& record) const {
    return measureOf(record.rotationMeasure, rotationMeasure) != dna3::RotationMeasure::Radian;
}

bool MLSource::inDegrees() const {
    return rotationMeasure != dna3::RotationMeasure::Radian;
}

std::uint32_t MLSource::indexOf(PersistentId operation) const {
    const n2io::LengthType slot = ids.slot(operation);
    if (slot != n2io::kInvalidSlot) {
        return (slot < indices.size()) ? indices[static_cast<std::size_t>(slot)] : kUnresolved;
    }
    for (std::size_t i = own; i < operations.size(); ++i) {
        if (operations[i].id == operation) {
            return static_cast<std::uint32_t>(i);
        }
    }
    return kUnresolved;
}

std::uint32_t MLSource::widthOf(std::size_t index) const {
    const Operation& op = operations[index];
    const std::uint32_t target = targets[index];
    if (target == kUnresolved) {
        return 0u;
    }
    return op.imported ? imports[target].width : recordWidth(op.type, target);
}

std::uint32_t MLSource::recordWidth(dna3::MLOperationType type, std::uint32_t target) const {
    if (target == kUnresolved) {
        return 0u;
    }
    if (type == dna3::MLOperationType::Gather) {
        return static_cast<std::uint32_t>(gathers[target].inputs.size());
    }
    if (type == dna3::MLOperationType::Network) {
        const auto record = layersOf(target);
        return (record.size() == 0ul) ? 0u : record[record.size() - 1ul].outputs;
    }
    if (type == dna3::MLOperationType::WeightedSum) {
        return weightedSums[target].numOutputs;
    }
    return 0u;
}

Result MLSource::read(const Fragment& fragment,
                      const ResidentUnits& resident,
                      ConstArrayView<const ComputeUnit*> published,
                      Captured<MLOperationUnit>* captured,
                      const Ports* ports,
                      n2io::UnitId unitId,
                      MemoryResource* memRes) {
    constexpr UnitType kTables[] = {dna3::units::mlOperationIdTable,
                                    dna3::units::mlNetwork,
                                    dna3::units::mlGather,
                                    dna3::units::mlWeightedSum,
                                    dna3::units::mlControlScatter,
                                    dna3::units::mlTransformScatter,
                                    dna3::units::meshRegionIdTable,
                                    dna3::units::jointIdTable};
    const auto descriptor = fragment.descriptor();
    coordinateSystem = descriptor.coordinateSystem();
    rotationSequence = descriptor.rotationSequence();
    rotationSigns = descriptor.rotationSigns();
    translationMeasure = descriptor.translationMeasure();
    rotationMeasure = descriptor.rotationMeasure();
    unit = unitId;
    // An id listing no operation table, or whose chunk states no LOD, reads nothing and waits for no unit.
    if (!holdsALOD(resident.setOf(unitId)) || !fragment.unit(dna3::units::mlOperationIdTable, unitId)) {
        return Status::Ok;
    }
    if (!resident.unitsReadable(kTables, unitId) || !resident.unitsReadable(kBehaviorInputTables, unitId)) {
        return Status::NotResident;
    }
    const auto view = fragment.mlOperations(unitId);
    ids = view.ids();
    const auto types = view.types();
    const auto regions = view.meshRegionIds();
    const auto dependencies = view.dependencyOperationIds();
    // An operation has a type; its regions and dependencies are none where their column ends ahead of its slot.
    if (types.length() < ids.length()) {
        return Status::ModuleRefused;
    }
    indices.assign(static_cast<std::size_t>(ids.length()), kUnresolved);
    operations.reserve(static_cast<std::size_t>(ids.length()));
    for (std::size_t slot = 0ul; slot < ids.length(); ++slot) {
        if (ids[slot] == PersistentId{}) {
            continue;
        }
        Operation op{};
        op.id = ids[slot];
        op.type = types[slot];
        if (slot < regions.length()) {
            op.regions = viewOf(regions[slot]);
        }
        if (slot < dependencies.length()) {
            op.dependencies = viewOf(dependencies[slot]);
        }
        op.imported = false;
        indices[slot] = static_cast<std::uint32_t>(operations.size());
        operations.push_back(op);
    }
    own = operations.size();
    // A finer id listing an operation table compiles against what this unit's are as it reads them.
    constexpr UnitType kOperations[] = {dna3::units::mlOperationIdTable};
    const bool keeps = (captured != nullptr) && fragment.unit(dna3::units::mlOperationIdTable, unitId) &&
                       resident.listedFiner(kOperations, unitId);
    if (operations.empty()) {
        if (keeps) {
            // Lengths of zero fit every field: this capture never refuses.
            captured->capture(memRes, MLOperationUnit::Lengths{0u, 0u, 0u});
        }
        return Status::Ok;
    }
    CoarserOperations resolved{fragment, resident, published, memRes};
    const ProducerWidths producers{fragment, unitId, &resolved, memRes};
    if (producers.status != Status::Ok) {
        return producers.status;
    }
    if (keeps) {
        const Status kept =
            (ports == nullptr) ? Status::ModuleRefused : readOperations(fragment, producers, *ports, unitId, captured, memRes);
        if (kept != Status::Ok) {
            return kept;
        }
    }

    // Every dependency on an operation of a coarser unit, once, after the unit's own, with what the coarser unit
    // holds of it.
    Vector<HeldOperation> appendedHeld{memRes};
    std::size_t numKeptIds = 0ul;
    for (std::size_t i = 0ul; i < own; ++i) {
        for (const auto dependency : operations[i].dependencies) {
            if ((dependency == PersistentId{}) || (indexOf(dependency) != kUnresolved)) {
                continue;
            }
            Status status = Status::Ok;
            const HeldOperation held = resolved.find(dependency, unitId, &status);
            if (held.width == 0u) {
                return (status == Status::NotResident) ? Status::NotResident : Status::ModuleRefused;
            }
            Operation appended{};
            appended.id = dependency;
            appended.type = held.type;
            appended.imported = (appended.type != dna3::MLOperationType::Gather);
            if (!appended.imported && (held.kept != nullptr)) {
                const MLOperationUnit::Lists lists = held.kept->listsOf(*held.entry);
                numKeptIds += lists.inputs.size() + lists.regions.size();
            }
            operations.push_back(appended);
            appendedHeld.push_back(held);
        }
    }
    // A coarser Gather's lists by id; `keptIds` is sized once, so the records' views of it hold.
    Vector<ConstArrayView<PersistentId>> appendedInputs{appendedHeld.size(), ConstArrayView<PersistentId>{}, memRes};
    keptIds.assign(numKeptIds, PersistentId{});
    SlotObjects objects{fragment, ports};
    std::size_t keptOffset = 0ul;
    for (std::size_t i = own; i < operations.size(); ++i) {
        const HeldOperation& held = appendedHeld[i - own];
        if (operations[i].imported) {
            continue;
        }
        const GatherLists lists = gatherListsOf(fragment, held, operations[i].id, &objects, &keptIds, keptOffset);
        if (!lists.named) {
            return Status::ModuleRefused;
        }
        keptOffset += (held.kept == nullptr) ? 0ul : (lists.inputs.size() + lists.regions.size());
        operations[i].regions = lists.regions;
        appendedInputs[i - own] = lists.inputs;
    }
    targets.assign(operations.size(), kUnresolved);

    // The operation a scatter row of `type` naming `operation` configures: none when this unit neither holds
    // nor imports it, when the row's kind is not the operation's or when a row configured it already (both
    // dna3algo's findings).
    const auto configured = [this](PersistentId operation, dna3::MLOperationType type) {
        const std::uint32_t index = indexOf(operation);
        if ((index == kUnresolved) || (operations[index].type != type) || (targets[index] != kUnresolved)) {
            return kUnresolved;
        }
        return index;
    };
    // The Network, Gather and WeightedSum records of the unit's own operations, each read from the row that counts
    // for its operation.
    const auto networkRows = fragment.mlNetworks(unitId).networks();
    const auto gatherRows = fragment.mlGathers(unitId).gathers();
    const auto sumRows = fragment.mlWeightedSums(unitId).weightedSums();
    for (std::size_t index = 0ul; index < own; ++index) {
        const dna3::MLOperationType type = operations[index].type;
        const ProducerWidths::Row* counted = producers.rowOf(operations[index].id, type);
        if (counted == nullptr) {
            continue;
        }
        if (type == dna3::MLOperationType::Network) {
            const auto layerRows = networkRows[counted->row].layers();
            Network record{static_cast<std::uint32_t>(layers.size()), static_cast<std::uint32_t>(layerRows.length())};
            for (n2io::LengthType l = 0u; l < layerRows.length(); ++l) {
                const auto layer = layerRows[l];
                Layer layerRecord{};
                layerRecord.inputs = layer.numInputs();
                layerRecord.outputs = layer.numOutputs();
                layerRecord.activation = layer.activationFunction();
                layerRecord.params = viewOf(layer.activationParams());
                layerRecord.weights = viewOf(layer.weights());
                layerRecord.biases = viewOf(layer.biases());
                layers.push_back(layerRecord);
            }
            targets[index] = static_cast<std::uint32_t>(networks.size());
            networks.push_back(record);
        } else if (type == dna3::MLOperationType::Gather) {
            Gather record{};
            record.inputs = viewOf(gatherRows[counted->row].inputControlIds());
            targets[index] = static_cast<std::uint32_t>(gathers.size());
            gathers.push_back(record);
        } else {
            WeightedSum record{};
            record.weights = viewOf(sumRows[counted->row].weights());
            record.numOutputs = counted->width;
            targets[index] = static_cast<std::uint32_t>(weightedSums.size());
            weightedSums.push_back(record);
        }
    }
    // A coarser Gather is gathered again from its inputs; an import becomes the Gather of its producer's width.
    for (std::size_t i = own; i < operations.size(); ++i) {
        if (!operations[i].imported) {
            targets[i] = static_cast<std::uint32_t>(gathers.size());
            gathers.push_back(Gather{appendedInputs[i - own]});
        }
    }
    // A scatter row lives in the unit whose operation table holds its operation.
    const auto controlScatterRows = fragment.mlControlScatters(unitId).controlScatters();
    for (n2io::LengthType r = 0u; r < controlScatterRows.length(); ++r) {
        const auto row = controlScatterRows[r];
        const std::uint32_t index = configured(row.mlOperationId(), dna3::MLOperationType::ControlScatter);
        if (index == kUnresolved) {
            continue;
        }
        ControlScatter record{};
        record.outputs = viewOf(row.outputMLControlIds());
        record.defaults = viewOf(row.defaultValues());
        record.sources = viewOf(row.sourceIndices());
        targets[index] = static_cast<std::uint32_t>(controlScatters.size());
        controlScatters.push_back(record);
    }
    const auto transformScatterRows = fragment.mlTransformScatters(unitId).transformScatters();
    for (n2io::LengthType r = 0u; r < transformScatterRows.length(); ++r) {
        const auto row = transformScatterRows[r];
        const std::uint32_t index = configured(row.mlOperationId(), dna3::MLOperationType::TransformScatter);
        if (index == kUnresolved) {
            continue;
        }
        TransformScatter record{};
        const auto joints = row.outputJointIds();
        const auto attributes = row.outputAttributes();
        const auto sources = row.sourceIndices();
        // Attributes or source indices absent beside the joints leave the scatter without rows (the
        // schema requires both; dna3algo::validate's RequiredColumnAbsent).
        if ((attributes.length() != 0u) && (sources.length() != 0u)) {
            record.joints = viewOf(joints);
            record.attributes = viewOf(attributes);
            record.sources = viewOf(sources);
        }
        record.coordinateSystem = row.coordinateSystem();
        record.rotationSequence = row.rotationSequence();
        record.rotationSigns = row.rotationSigns();
        record.translationMeasure = row.translationMeasure();
        record.rotationMeasure = row.rotationMeasure();
        targets[index] = static_cast<std::uint32_t>(transformScatters.size());
        transformScatters.push_back(record);
    }
    for (std::size_t i = own; i < operations.size(); ++i) {
        Operation& importedOperation = operations[i];
        if (!importedOperation.imported) {
            continue;
        }
        const std::uint32_t width = appendedHeld[i - own].width;
        const std::uint32_t span = ml::intermediateWidth(importedOperation.type, width);
        importedOperation.type = dna3::MLOperationType::Gather;
        targets[i] = static_cast<std::uint32_t>(imports.size());
        imports.push_back(Import{importedOperation.id, width, span});
    }
    return Status::Ok;
}

namespace ml {

std::uint32_t intermediateWidth(dna3::MLOperationType type, std::uint32_t width) {
    return (type == dna3::MLOperationType::Network) ? roundUp(width, 4u) : width;
}

bool operationWidths(const Fragment& fragment,
                     const ResidentUnits& loaded,
                     ConstArrayView<const ComputeUnit*> published,
                     std::uint32_t lod,
                     Vector<std::uint32_t>* widths) {
    const ConstArrayView<UnitType> sources{kMLOperationWidths.sources, kMLOperationWidths.numSources};
    MemoryResource* memRes = widths->get_allocator().getMemoryResource();
    const auto operations = fragment.mlOperations(lod);
    const auto ids = operations.ids();
    const auto types = operations.types();
    const n2io::LengthType numEntries = std::min(ids.length(), types.length());
    if (!loaded.holdsAFinerSet(lod)) {
        widths->assign(static_cast<std::size_t>(ids.length()), 0u);
        return true;
    }
    if (!loaded.unitsReadable(sources, lod)) {
        return false;
    }
    CoarserOperations resolved{fragment, loaded, published, memRes};
    const ProducerWidths producers{fragment, lod, &resolved, memRes};
    const bool waits = (producers.status == Status::NotResident);
    if (!waits) {
        widths->assign(static_cast<std::size_t>(ids.length()), 0u);
        for (std::size_t i = 0ul; i < numEntries; ++i) {
            const bool stored = (types[i] == dna3::MLOperationType::Network) || (types[i] == dna3::MLOperationType::WeightedSum);
            if (stored && (ids[i] != PersistentId{})) {
                (*widths)[i] = intermediateWidth(types[i], producers.of(ids[i], types[i]));
            }
        }
    }
    return !waits;
}

}  // namespace ml

N2IO_IGNORE_USELESS_CAST_POP

}  // namespace rl5
