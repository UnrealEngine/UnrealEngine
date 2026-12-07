// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna3algo/Analysis.h"
#include "dna3algo/Characterization.h"
#include "dna3algo/Common.h"
#include "dna3algo/PartForest.h"
#include "dna3algo/PhaseChains.h"
#include "dna3algo/SlotLists.h"

#include <dna3/Fragment.h>
#include <dna3/types/Objects.h>
#include <dna3/views/ExpressionPhases.h>
#include <dna3/views/PSDDefinitions.h>
#include <dna3/views/PartMembers.h>
#include <dna3/views/Parts.h>
#include <dna3/views/SplitJoints.h>

#include <n2io/Buffer.h>
#include <n2io/Macros.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace dna3algo {

AffectedJointsEnumerator::~AffectedJointsEnumerator() = default;

namespace {

using impl::IdColumn;
using impl::idLess;
using IdSet = pma::Vector<n2io::PersistentId>;

constexpr n2io::UnitType kTables[] = {dna3::units::expressionPhaseIdTable,
                                      dna3::units::psdDefinitionIdTable,
                                      dna3::units::splitJointIdTable,
                                      dna3::units::partIdTable,
                                      dna3::units::partMembers};

// Sorts `set` into a set: ascending by idLess, each id once.
void settleSet(IdSet* set) {
    std::sort(set->begin(), set->end(), idLess);
    set->erase(std::unique(set->begin(), set->end()), set->end());
}

// `into` becomes its union with `from`, both sets; `scratch` is reused.
void unite(IdSet* into, const IdSet& from, IdSet* scratch) {
    scratch->clear();
    std::set_union(into->begin(), into->end(), from.begin(), from.end(), std::back_inserter(*scratch), idLess);
    into->swap(*scratch);
}

struct JointCollector : MemberEnumerator {
    IdSet* joints;

    explicit JointCollector(IdSet* joints_) :
        joints{joints_} {
    }

    bool visit(n2io::PersistentId /*owner*/, n2io::PersistentId member) override {
        joints->push_back(member);
        return true;
    }
};

N2IO_IGNORE_USELESS_CAST_PUSH

// The sets of one fragment's phases, settled on demand by a depth-first
// walk over the sets each needs. A node is a phase slot, or - past the
// phase slots - the inputs of a complex phase: the union of the sets of
// its non-corrective inputs, which every role of every definition naming
// that complex phase needs.
class AffectedJointsWalk {
public:
    AffectedJointsWalk(const dna3::Fragment& fragment, const pma::PolyAllocator<char>& alloc);

    const IdColumn& phases() const {
        return graph.phases();
    }

    // Settles the set of the phase at `slot` and every set it needs; false
    // when one has no value.
    bool settle(n2io::LengthType slot);

    // Delivers the phase at `slot` when its set is settled and
    // characterised: a slot not keying its own id, which no settle reaches,
    // is passed by.
    void deliver(n2io::LengthType slot, AffectedJointsEnumerator* enumerator, impl::Delivery* delivery) const {
        if (states[static_cast<std::size_t>(slot)] != State::Characterised) {
            return;
        }
        const IdSet& set = sets[static_cast<std::size_t>(slot)];
        ++delivery->delivered;
        delivery->stopped = !enumerator->visit(phases()[slot], {set.data(), set.size()});
    }

private:
    enum class State : std::uint8_t {
        Open,
        OnPath,
        Characterised,
        Unrestricted
    };

    enum class Kind : std::uint8_t {
        Listed,
        PSD,
        Split,
        Inputs,
        None
    };

    struct Frame {
        n2io::LengthType node;
        std::size_t first;
        std::size_t next;
        std::size_t end;
    };

    void indexParts(const dna3::Fragment& fragment);
    void indexDefinitions(const dna3::PSDDefinitions<dna3::ReadOnly>& definitions);
    Kind kindOf(n2io::LengthType node) const;
    bool enter(n2io::LengthType node);
    bool needsOf(Kind kind, n2io::LengthType node);
    bool needsOfDefinitions(n2io::LengthType slot);
    bool needsOfInputs(n2io::LengthType complex);
    bool needsOfSplit(n2io::LengthType slot);
    void finish(const Frame& frame);
    const IdSet& partJoints(n2io::LengthType part);
    const IdSet& splitJointJoints(n2io::LengthType splitJoint);
    void unitePartsOf(av::ConstArrayView<n2io::LengthType> parts, IdSet* into);
    void filterSplit(n2io::LengthType slot, const IdSet& base, IdSet* into);

    const dna3::Fragment* fragment;
    impl::PhaseGraph graph;
    n2io::LengthType numPhases;
    impl::IdListColumn splitJointLists;
    IdColumn splitJointIds;
    n2io::Buffer<const float> multipliers;
    IdColumn partIds;
    impl::SlotLists listingParts;
    impl::SlotLists splitJointParts;
    impl::SlotLists roleComplexes;
    pma::Vector<State> states;
    pma::Vector<IdSet> sets;
    pma::Vector<std::uint8_t> partSettled;
    pma::Vector<IdSet> partSets;
    pma::Vector<std::uint8_t> splitJointSettled;
    pma::Vector<IdSet> splitJointSets;
    pma::Vector<n2io::LengthType> needs;
    pma::Vector<Frame> path;
    IdSet scratch;
    IdSet keep;
    IdSet drop;
};

AffectedJointsWalk::AffectedJointsWalk(const dna3::Fragment& fragment_, const pma::PolyAllocator<char>& alloc_) :
    fragment{&fragment_},
    graph{fragment_, alloc_},
    numPhases{graph.phases().length()},
    splitJointLists{fragment_.expressionPhases().splitJointIds()},
    splitJointIds{fragment_.splitJoints().ids()},
    multipliers{fragment_.splitJoints().multipliers()},
    partIds{fragment_.parts().ids()},
    listingParts{alloc_},
    splitJointParts{alloc_},
    roleComplexes{alloc_},
    states{impl::makeVec<State>(alloc_)},
    sets{impl::makeVec<IdSet>(alloc_)},
    partSettled{impl::makeVec<std::uint8_t>(alloc_)},
    partSets{impl::makeVec<IdSet>(alloc_)},
    splitJointSettled{impl::makeVec<std::uint8_t>(alloc_)},
    splitJointSets{impl::makeVec<IdSet>(alloc_)},
    needs{impl::makeVec<n2io::LengthType>(alloc_)},
    path{impl::makeVec<Frame>(alloc_)},
    scratch{impl::makeVec<n2io::PersistentId>(alloc_)},
    keep{impl::makeVec<n2io::PersistentId>(alloc_)},
    drop{impl::makeVec<n2io::PersistentId>(alloc_)} {
    const std::size_t numNodes = static_cast<std::size_t>(numPhases) * 2u;
    states.assign(numNodes, State::Open);
    sets.assign(numNodes, impl::makeVec<n2io::PersistentId>(alloc_));
    partSettled.assign(static_cast<std::size_t>(partIds.length()), std::uint8_t{0});
    partSets.assign(static_cast<std::size_t>(partIds.length()), impl::makeVec<n2io::PersistentId>(alloc_));
    splitJointSettled.assign(static_cast<std::size_t>(splitJointIds.length()), std::uint8_t{0});
    splitJointSets.assign(static_cast<std::size_t>(splitJointIds.length()), impl::makeVec<n2io::PersistentId>(alloc_));
    indexParts(fragment_);
    indexDefinitions(fragment_.psdDefinitions());
}

// The phases and split joints each keyed part lists, by phase and split
// joint slot.
void AffectedJointsWalk::indexParts(const dna3::Fragment& fragment_) {
    const auto members = fragment_.partMembers();
    const auto owners = members.partIds();
    const auto objectTypes = members.objectTypes();
    const auto lists = members.memberIds();
    const n2io::LengthType numEntries = impl::listingLength(owners, objectTypes, lists);
    for (n2io::LengthType e = 0; e < numEntries; ++e) {
        const n2io::LengthType part = impl::keyedSlot(partIds, owners[e]);
        const bool phase = objectTypes[e] == dna3::objects::ExpressionPhase;
        if (part == n2io::kInvalidSlot || (!phase && objectTypes[e] != dna3::objects::SplitJoint)) {
            continue;
        }
        const IdColumn listed = lists[e];
        for (n2io::LengthType i = 0; i < listed.length(); ++i) {
            const n2io::LengthType member = impl::keyedSlot(phase ? graph.phases() : splitJointIds, listed[i]);
            if (member != n2io::kInvalidSlot) {
                (phase ? listingParts : splitJointParts).add(member, part);
            }
        }
    }
    listingParts.settle(numPhases);
    splitJointParts.settle(splitJointIds.length());
}

// The complex phase slot of each definition every phase is the complex,
// target or corrective phase of, by phase slot; a slot holding no id is no
// definition, and one naming a complex phase the table does not key is
// listed as kInvalidSlot.
void AffectedJointsWalk::indexDefinitions(const dna3::PSDDefinitions<dna3::ReadOnly>& definitions) {
    const IdColumn ids = definitions.ids();
    const IdColumn roles[3] = {definitions.complexExpressionPhaseIds(),
                               definitions.targetExpressionPhaseIds(),
                               definitions.correctiveExpressionPhaseIds()};
    for (n2io::LengthType d = 0; d < ids.length(); ++d) {
        if (impl::isNull(ids[d])) {
            continue;
        }
        const n2io::LengthType complex = graph.complexOf(d);
        for (const IdColumn& role : roles) {
            const n2io::LengthType phase = d < role.length() ? impl::keyedSlot(graph.phases(), role[d]) : n2io::kInvalidSlot;
            if (phase != n2io::kInvalidSlot) {
                roleComplexes.add(phase, complex);
            }
        }
    }
    roleComplexes.settle(numPhases);
}

AffectedJointsWalk::Kind AffectedJointsWalk::kindOf(n2io::LengthType node) const {
    if (node >= numPhases) {
        return Kind::Inputs;
    }
    if (listingParts.of(node).size() != 0u) {
        return Kind::Listed;
    }
    if (roleComplexes.of(node).size() != 0u) {
        return Kind::PSD;
    }
    return graph.isSplit(node) ? Kind::Split : Kind::None;
}

bool AffectedJointsWalk::settle(n2io::LengthType slot) {
    if (states[static_cast<std::size_t>(slot)] != State::Open) {
        return true;
    }
    if (!enter(slot)) {
        return false;
    }
    while (!path.empty()) {
        Frame& frame = path.back();
        if (frame.next == frame.end) {
            const Frame done = frame;
            finish(done);
            needs.resize(done.first);
            path.pop_back();
            continue;
        }
        const n2io::LengthType need = needs[frame.next++];
        const State state = states[static_cast<std::size_t>(need)];
        if (state == State::OnPath || (state == State::Open && !enter(need))) {
            return false;
        }
    }
    return true;
}

// Settles a node that needs no other set; otherwise pushes its frame with
// the sets it needs. False when one of them has no value.
bool AffectedJointsWalk::enter(n2io::LengthType node) {
    const Kind kind = kindOf(node);
    State& state = states[static_cast<std::size_t>(node)];
    if (kind == Kind::Listed) {
        unitePartsOf(listingParts.of(node), &sets[static_cast<std::size_t>(node)]);
        state = State::Characterised;
        return true;
    }
    if (kind == Kind::None) {
        state = State::Unrestricted;
        return true;
    }
    const std::size_t first = needs.size();
    if (!needsOf(kind, node)) {
        return false;
    }
    const auto own = needs.begin() + static_cast<std::ptrdiff_t>(first);
    std::sort(own, needs.end());
    needs.erase(std::unique(own, needs.end()), needs.end());
    state = State::OnPath;
    path.push_back(Frame{node, first, first, needs.size()});
    return true;
}

bool AffectedJointsWalk::needsOf(Kind kind, n2io::LengthType node) {
    if (kind == Kind::PSD) {
        return needsOfDefinitions(node);
    }
    return kind == Kind::Inputs ? needsOfInputs(node - numPhases) : needsOfSplit(node);
}

// The inputs node of the complex phase of every definition the phase at
// `slot` is in.
bool AffectedJointsWalk::needsOfDefinitions(n2io::LengthType slot) {
    for (const n2io::LengthType complex : roleComplexes.of(slot)) {
        if (complex == n2io::kInvalidSlot) {
            return false;
        }
        needs.push_back(numPhases + complex);
    }
    return true;
}

// The inputs of the phase at `complex` that are no corrective - whose
// Split chain ends in no definition's corrective.
bool AffectedJointsWalk::needsOfInputs(n2io::LengthType complex) {
    const IdColumn inputs = graph.inputsOf(complex);
    for (n2io::LengthType i = 0; i < inputs.length(); ++i) {
        const n2io::LengthType input = impl::keyedSlot(graph.phases(), inputs[i]);
        if (input == n2io::kInvalidSlot && !impl::isNull(inputs[i])) {
            return false;
        }
        if (input != n2io::kInvalidSlot && graph.definitionThrough(input) == n2io::kInvalidSlot) {
            needs.push_back(input);
        }
    }
    return true;
}

bool AffectedJointsWalk::needsOfSplit(n2io::LengthType slot) {
    const IdColumn inputs = graph.inputsOf(slot);
    const n2io::LengthType source = inputs.length() != 0u ? impl::keyedSlot(graph.phases(), inputs[0]) : n2io::kInvalidSlot;
    if (source == n2io::kInvalidSlot) {
        return false;
    }
    needs.push_back(source);
    return true;
}

// The set of a frame's node from the settled sets it needs.
void AffectedJointsWalk::finish(const Frame& frame) {
    State& state = states[static_cast<std::size_t>(frame.node)];
    for (std::size_t n = frame.first; n < frame.end; ++n) {
        if (states[static_cast<std::size_t>(needs[n])] == State::Unrestricted) {
            state = State::Unrestricted;
            return;
        }
    }
    IdSet& set = sets[static_cast<std::size_t>(frame.node)];
    if (kindOf(frame.node) == Kind::Split) {
        filterSplit(frame.node, sets[static_cast<std::size_t>(needs[frame.first])], &set);
    } else {
        for (std::size_t n = frame.first; n < frame.end; ++n) {
            unite(&set, sets[static_cast<std::size_t>(needs[n])], &scratch);
        }
    }
    state = State::Characterised;
}

// membersOf refuses nothing here: the enumerator is given, Transitive with
// Slot is a valid configuration and the part is keyed.
const IdSet& AffectedJointsWalk::partJoints(n2io::LengthType part) {
    IdSet& joints = partSets[static_cast<std::size_t>(part)];
    if (partSettled[static_cast<std::size_t>(part)] == 0u) {
        JointCollector collector{&joints};
        N2IO_UNUSED(membersOf(*fragment, partIds[part], dna3::objects::Joint, Traversal::Transitive, Order::Slot, &collector));
        settleSet(&joints);
        partSettled[static_cast<std::size_t>(part)] = 1u;
    }
    return joints;
}

// The joints of every part listing the split joint at `splitJoint`.
const IdSet& AffectedJointsWalk::splitJointJoints(n2io::LengthType splitJoint) {
    IdSet& joints = splitJointSets[static_cast<std::size_t>(splitJoint)];
    if (splitJointSettled[static_cast<std::size_t>(splitJoint)] == 0u) {
        unitePartsOf(splitJointParts.of(splitJoint), &joints);
        splitJointSettled[static_cast<std::size_t>(splitJoint)] = 1u;
    }
    return joints;
}

void AffectedJointsWalk::unitePartsOf(av::ConstArrayView<n2io::LengthType> parts, IdSet* into) {
    for (const n2io::LengthType part : parts) {
        unite(into, partJoints(part), &scratch);
    }
}

// `base` less what the Split at `slot` does not keep, into `into`.
void AffectedJointsWalk::filterSplit(n2io::LengthType slot, const IdSet& base, IdSet* into) {
    keep.clear();
    drop.clear();
    const IdColumn listed = slot < splitJointLists.length() ? splitJointLists[slot] : IdColumn{};
    for (n2io::LengthType i = 0; i < listed.length(); ++i) {
        const n2io::LengthType s = impl::keyedSlot(splitJointIds, listed[i]);
        if (s == n2io::kInvalidSlot || s >= multipliers.length()) {
            continue;
        }
        unite(multipliers[s] != 0.0f ? &keep : &drop, splitJointJoints(s), &scratch);
    }
    scratch.clear();
    std::set_difference(keep.begin(), keep.end(), drop.begin(), drop.end(), std::back_inserter(scratch), idLess);
    into->clear();
    std::set_intersection(scratch.begin(), scratch.end(), base.begin(), base.end(), std::back_inserter(*into), idLess);
}

N2IO_IGNORE_USELESS_CAST_POP

// Whether a scratch per entry of every table the walk reads is addressable.
// The phase table sizes two nodes a slot.
bool scratchesHold(const dna3::Fragment& fragment) {
    const IdColumn phases = fragment.expressionPhases().ids();
    return phases.length() <= SIZE_MAX / 2u && impl::scratchHolds(fragment.parts().ids()) &&
           impl::scratchHolds(fragment.splitJoints().ids()) && impl::scratchHolds(fragment.psdDefinitions().ids());
}

// The verdict both forms reach before the walk: Ok to walk.
Status walkVerdict(const dna3::Fragment& fragment, const AffectedJointsEnumerator* enumerator) {
    if (enumerator == nullptr) {
        return Status::NullArgument;
    }
    if (impl::unitsUnfetched(fragment, kTables)) {
        return Status::Incomplete;
    }
    return Status::Ok;
}

}  // namespace

Result affectedJointsOf(const dna3::Fragment& fragment,
                        n2io::PersistentId phase,
                        AffectedJointsEnumerator* enumerator,
                        dna3::MemoryResource* memRes) {
    const Status gate = walkVerdict(fragment, enumerator);
    if (gate != Status::Ok) {
        return Result{gate, 0u};
    }
    const n2io::LengthType slot = impl::keyedSlot(fragment.expressionPhases().ids(), phase);
    if (slot == n2io::kInvalidSlot) {
        return Result{Status::InvalidTarget, 0u};
    }
    if (!scratchesHold(fragment)) {
        return Result{Status::ValidationFailed, 0u};
    }
    AffectedJointsWalk walk{fragment, pma::PolyAllocator<char>{memRes}};
    if (!walk.settle(slot)) {
        return Result{Status::CorrectiveChainBroken, 0u};
    }
    impl::Delivery delivery;
    walk.deliver(slot, enumerator, &delivery);
    return delivery.verdict();
}

Result affectedJoints(const dna3::Fragment& fragment, AffectedJointsEnumerator* enumerator, dna3::MemoryResource* memRes) {
    const Status gate = walkVerdict(fragment, enumerator);
    if (gate != Status::Ok) {
        return Result{gate, 0u};
    }
    if (!scratchesHold(fragment)) {
        return Result{Status::ValidationFailed, 0u};
    }
    AffectedJointsWalk walk{fragment, pma::PolyAllocator<char>{memRes}};
    const IdColumn& ids = walk.phases();
    for (n2io::LengthType p = 0; p < ids.length(); ++p) {
        if (impl::keyedSlot(ids, ids[p]) == p && !walk.settle(p)) {
            return Result{Status::CorrectiveChainBroken, 0u};
        }
    }
    impl::Delivery delivery;
    for (n2io::LengthType p = 0; p < ids.length() && !delivery.stopped; ++p) {
        walk.deliver(p, enumerator, &delivery);
    }
    return delivery.verdict();
}

}  // namespace dna3algo
