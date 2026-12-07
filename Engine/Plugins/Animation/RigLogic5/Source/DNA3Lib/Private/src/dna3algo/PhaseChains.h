// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "dna3algo/Analysis.h"
#include "dna3algo/Common.h"

#include <dna3/Fragment.h>
#include <dna3/Types.h>
#include <dna3/views/PSDDefinitions.h>

#include <n2io/Buffer.h>
#include <n2io/Macros.h>
#include <n2io/PersistentId.h>
#include <n2io/TypeDefs.h>

#include <cstddef>

namespace dna3algo {
namespace impl {

using IdColumn = n2io::Buffer<const n2io::PersistentId>;
using FunctionTypeColumn = n2io::Buffer<const dna3::ExpressionFunctionType>;
using IdListColumn = n2io::Buffer<n2io::Buffer<const n2io::PersistentId>>;

// A Split slot of a chain memo not walked yet; no phase slot reaches it.
constexpr n2io::LengthType kUnwalked = n2io::kInvalidSlot - 1u;

N2IO_IGNORE_USELESS_CAST_PUSH

// The phase slot ending the Split source chain from `slot`: `slot` itself
// for a phase that is no Split (one without a function type included);
// kInvalidSlot when the chain breaks - a Split with no input, a source the
// table does not key - or returns on itself: a chain cannot be longer than
// the phase table. `ends`, when given, holds one entry per phase slot,
// kUnwalked at first, and memoises the end of each Split slot walked: a
// slot is marked as ending nowhere when met, so a chain returning to it
// ends there, and takes the end the walk found behind it.
inline n2io::LengthType splitChainEnd(const IdColumn& ids,
                                      const FunctionTypeColumn& functionTypes,
                                      const IdListColumn& inputLists,
                                      n2io::LengthType slot,
                                      pma::Vector<n2io::LengthType>* ends = nullptr) {
    n2io::LengthType end = n2io::kInvalidSlot;
    n2io::LengthType at = slot;
    for (n2io::LengthType step = 0; step < ids.length() && at != n2io::kInvalidSlot; ++step) {
        if (at >= functionTypes.length() || functionTypes[at] != dna3::ExpressionFunctionType::Split) {
            end = at;
            break;
        }
        if (ends != nullptr) {
            n2io::LengthType& memo = (*ends)[static_cast<std::size_t>(at)];
            if (memo != kUnwalked) {
                end = memo;
                break;
            }
            memo = n2io::kInvalidSlot;
        }
        at = at < inputLists.length() && inputLists[at].length() != 0u ? keyedSlot(ids, inputLists[at][0]) : n2io::kInvalidSlot;
    }
    if (ends != nullptr && end != n2io::kInvalidSlot) {
        for (at = slot; at != end && (*ends)[static_cast<std::size_t>(at)] == n2io::kInvalidSlot;
             at = keyedSlot(ids, inputLists[at][0])) {
            (*ends)[static_cast<std::size_t>(at)] = end;
        }
    }
    return end;
}

// The PSD definitions of one fragment by the corrective each lists: a slot
// holding an id, within both columns, lists its corrective, and where two
// list one phase the first in table order stands for it.
struct CorrectiveListings {
    IdColumn definitionIds;
    IdColumn correctives;

    explicit CorrectiveListings(const dna3::PSDDefinitions<dna3::ReadOnly>& definitions) :
        definitionIds{definitions.ids()},
        correctives{definitions.correctiveExpressionPhaseIds()} {
    }

    n2io::LengthType length() const {
        return definitionIds.length() < correctives.length() ? definitionIds.length() : correctives.length();
    }

    // The definition slot standing for `phase`; kInvalidSlot when none
    // lists it.
    n2io::LengthType definitionOf(n2io::PersistentId phase) const {
        const n2io::LengthType listed = length();
        for (n2io::LengthType d = 0; d < listed; ++d) {
            if (correctives[d] == phase && !isNull(definitionIds[d])) {
                return d;
            }
        }
        return n2io::kInvalidSlot;
    }

    // definitionOf for every phase `phaseIds` keys, by phase slot, in one
    // pass over the definitions: filled back to front, the first listing
    // of a phase is the one left standing.
    void definitionsBySlot(const IdColumn& phaseIds, pma::Vector<n2io::LengthType>* bySlot) const {
        bySlot->assign(static_cast<std::size_t>(phaseIds.length()), n2io::kInvalidSlot);
        for (n2io::LengthType d = length(); d-- > 0u;) {
            const n2io::LengthType slot = keyedSlot(phaseIds, correctives[d]);
            if (slot != n2io::kInvalidSlot && !isNull(definitionIds[d])) {
                (*bySlot)[static_cast<std::size_t>(slot)] = d;
            }
        }
    }
};

// Whether a scratch of one entry per entry of `ids` is addressable: a
// stated length past std::size_t (a 32-bit build) is not.
inline bool scratchHolds(const IdColumn& ids) {
    return static_cast<n2io::LengthType>(static_cast<std::size_t>(ids.length())) == ids.length();
}

// One fragment's phase graph as the PSD layer and affected-joint walks read
// it: a phase's inputs, a definition's complex phase, and the definition a
// phase stands for through its Split chain, the chain ends memoised per
// phase slot. Its scratch is one entry per phase slot.
class PhaseGraph {
public:
    PhaseGraph(const dna3::Fragment& fragment, const pma::PolyAllocator<char>& alloc) :
        phaseIds_{fragment.expressionPhases().ids()},
        functionTypes_{fragment.expressionPhases().functionTypes()},
        inputLists_{fragment.expressionPhases().inputPhaseIds()},
        listings_{fragment.psdDefinitions()},
        complexes_{fragment.psdDefinitions().complexExpressionPhaseIds()},
        definitionOfSlot_{makeVec<n2io::LengthType>(alloc)},
        chainEnds_{makeVec<n2io::LengthType>(alloc)} {
        listings_.definitionsBySlot(phaseIds_, &definitionOfSlot_);
        chainEnds_.assign(static_cast<std::size_t>(phaseIds_.length()), kUnwalked);
    }

    const IdColumn& phases() const {
        return phaseIds_;
    }

    const IdColumn& definitions() const {
        return listings_.definitionIds;
    }

    bool isSplit(n2io::LengthType slot) const {
        return slot < functionTypes_.length() && functionTypes_[slot] == dna3::ExpressionFunctionType::Split;
    }

    IdColumn inputsOf(n2io::LengthType slot) const {
        return slot < inputLists_.length() ? inputLists_[slot] : IdColumn{};
    }

    // The phase slot of definition `definition`'s complex phase;
    // kInvalidSlot when the fragment does not key it or it names none.
    n2io::LengthType complexOf(n2io::LengthType definition) const {
        return definition < complexes_.length() ? keyedSlot(phaseIds_, complexes_[definition]) : n2io::kInvalidSlot;
    }

    // The definition whose corrective the phase at `slot` stands for through
    // its Split chain; kInvalidSlot for kInvalidSlot, a base phase listed as
    // no corrective, and a chain that breaks or returns on itself. A slot
    // that is no Split skips the call into the chain walk: measured, the PSD
    // layer queries cost 3 to 6 percent fewer instructions on a PSD rig.
    n2io::LengthType definitionThrough(n2io::LengthType slot) {
        const n2io::LengthType end =
            isSplit(slot) ? splitChainEnd(phaseIds_, functionTypes_, inputLists_, slot, &chainEnds_) : slot;
        return end == n2io::kInvalidSlot ? n2io::kInvalidSlot : definitionOfSlot_[static_cast<std::size_t>(end)];
    }

private:
    IdColumn phaseIds_;
    FunctionTypeColumn functionTypes_;
    IdListColumn inputLists_;
    CorrectiveListings listings_;
    IdColumn complexes_;
    pma::Vector<n2io::LengthType> definitionOfSlot_;
    pma::Vector<n2io::LengthType> chainEnds_;
};

N2IO_IGNORE_USELESS_CAST_POP

}  // namespace impl
}  // namespace dna3algo
