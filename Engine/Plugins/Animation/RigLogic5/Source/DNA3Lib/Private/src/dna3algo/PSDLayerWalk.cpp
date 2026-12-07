// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna3algo/PSDLayerWalk.h"

#include <n2io/Macros.h>

#include <cstddef>
#include <cstdint>

namespace dna3algo {
namespace impl {

N2IO_IGNORE_USELESS_CAST_PUSH

PSDLayerWalk::PSDLayerWalk(const dna3::Fragment& fragment, const pma::PolyAllocator<char>& alloc_) :
    graph{fragment, alloc_},
    baseInputs{alloc_},
    holders{alloc_},
    marks{makeVec<n2io::LengthType>(alloc_)},
    shared{makeVec<n2io::LengthType>(alloc_)},
    touched{makeVec<n2io::LengthType>(alloc_)},
    layers{makeVec<std::uint32_t>(alloc_)},
    states{makeVec<State>(alloc_)},
    below{makeVec<n2io::LengthType>(alloc_)},
    path{makeVec<Frame>(alloc_)} {
    const auto numPhases = static_cast<std::size_t>(graph.phases().length());
    collectBases(alloc_);
    marks.assign(numPhases, n2io::kInvalidSlot);
    shared.assign(numPhases, 0u);
    layers.assign(numPhases, 0u);
    states.assign(numPhases, State::Open);
}

// A complex phase named by several definitions, and a base input listed
// several times, is added once: the lists stay one entry per distinct base
// input of each complex phase.
void PSDLayerWalk::collectBases(const pma::PolyAllocator<char>& alloc) {
    const auto numPhases = static_cast<std::size_t>(graph.phases().length());
    auto collected = makeVec<std::uint8_t>(alloc);
    collected.assign(numPhases, 0u);
    // taken[s] == c: base input s already added for complex phase c.
    auto taken = makeVec<n2io::LengthType>(alloc);
    taken.assign(numPhases, n2io::kInvalidSlot);
    for (n2io::LengthType d = 0; d < graph.definitions().length(); ++d) {
        const n2io::LengthType complex = isNull(graph.definitions()[d]) ? n2io::kInvalidSlot : graph.complexOf(d);
        if (complex == n2io::kInvalidSlot || collected[static_cast<std::size_t>(complex)] != 0u) {
            continue;
        }
        collected[static_cast<std::size_t>(complex)] = 1u;
        const IdColumn inputs = graph.inputsOf(complex);
        for (n2io::LengthType i = 0; i < inputs.length(); ++i) {
            const n2io::LengthType slot = keyedSlot(graph.phases(), inputs[i]);
            if (slot != n2io::kInvalidSlot && taken[static_cast<std::size_t>(slot)] != complex &&
                graph.definitionThrough(slot) == n2io::kInvalidSlot) {
                taken[static_cast<std::size_t>(slot)] = complex;
                baseInputs.add(complex, slot);
                holders.add(slot, complex);
            }
        }
    }
    baseInputs.settle(graph.phases().length());
    holders.settle(graph.phases().length());
}

bool PSDLayerWalk::settle(n2io::LengthType definition) {
    const n2io::LengthType complex = graph.complexOf(definition);
    return complex != n2io::kInvalidSlot && settleComplex(complex);
}

bool PSDLayerWalk::settleComplex(n2io::LengthType complex) {
    if (states[static_cast<std::size_t>(complex)] == State::Settled) {
        return true;
    }
    if (!enter(complex)) {
        return false;
    }
    while (!path.empty()) {
        Frame& frame = path.back();
        if (frame.next < frame.end) {
            const n2io::LengthType next = below[frame.next++];
            const State state = states[static_cast<std::size_t>(next)];
            if (state == State::OnPath) {
                return false;
            }
            if (state == State::Settled) {
                raise(frame.complex, layers[static_cast<std::size_t>(next)]);
            } else if (!enter(next)) {
                return false;
            }
            continue;
        }
        const Frame done = frame;
        states[static_cast<std::size_t>(done.complex)] = State::Settled;
        below.resize(done.offset);
        path.pop_back();
        if (!path.empty()) {
            raise(path.back().complex, layers[static_cast<std::size_t>(done.complex)]);
        }
    }
    return true;
}

// Puts `complex` on the path at layer 1 with its definitions below
// stacked; false when a definition whose corrective it lists names no
// complex phase the fragment keys.
bool PSDLayerWalk::enter(n2io::LengthType complex) {
    states[static_cast<std::size_t>(complex)] = State::OnPath;
    layers[static_cast<std::size_t>(complex)] = 1u;
    const std::size_t offset = below.size();
    if (!stackListedBelow(complex)) {
        return false;
    }
    stackContainedBelow(complex);
    path.push_back(Frame{complex, offset, offset, below.size()});
    return true;
}

// The complex phases of the definitions whose correctives `complex` lists,
// each read through its Split chain.
bool PSDLayerWalk::stackListedBelow(n2io::LengthType complex) {
    const IdColumn inputs = graph.inputsOf(complex);
    for (n2io::LengthType i = 0; i < inputs.length(); ++i) {
        const n2io::LengthType definition = definitionOfInput(inputs[i]);
        if (definition == n2io::kInvalidSlot) {
            continue;
        }
        const n2io::LengthType listed = graph.complexOf(definition);
        if (listed == n2io::kInvalidSlot) {
            return false;
        }
        stackBelow(listed, complex);
    }
    return true;
}

// The complex phases contained in `complex`, found by counting, over the
// holders of each of its base inputs, the base inputs each holder shares
// with it.
void PSDLayerWalk::stackContainedBelow(n2io::LengthType complex) {
    const auto own = baseInputs.of(complex);
    for (const n2io::LengthType base : own) {
        for (const n2io::LengthType holder : holders.of(base)) {
            if (holder != complex && shared[static_cast<std::size_t>(holder)]++ == 0u) {
                touched.push_back(holder);
            }
        }
    }
    for (const n2io::LengthType holder : touched) {
        const std::size_t theirs = baseInputs.of(holder).size();
        if (theirs >= 2u && theirs < own.size() && shared[static_cast<std::size_t>(holder)] == theirs) {
            stackBelow(holder, complex);
        }
        shared[static_cast<std::size_t>(holder)] = 0u;
    }
    touched.clear();
}

void PSDLayerWalk::stackBelow(n2io::LengthType belowComplex, n2io::LengthType complex) {
    if (marks[static_cast<std::size_t>(belowComplex)] != complex) {
        marks[static_cast<std::size_t>(belowComplex)] = complex;
        below.push_back(belowComplex);
    }
}

// The definition whose corrective `input` stands for, through its Split
// chain; kInvalidSlot also for an id the fragment does not key.
n2io::LengthType PSDLayerWalk::definitionOfInput(n2io::PersistentId input) {
    return graph.definitionThrough(keyedSlot(graph.phases(), input));
}

void PSDLayerWalk::raise(n2io::LengthType complex, std::uint32_t belowLayer) {
    if (layers[static_cast<std::size_t>(complex)] < belowLayer + 1u) {
        layers[static_cast<std::size_t>(complex)] = belowLayer + 1u;
    }
}

N2IO_IGNORE_USELESS_CAST_POP

}  // namespace impl
}  // namespace dna3algo
