// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/modules/joints/JointsSource.h"

#include "riglogic5/types/JointAttributes.h"
#include "riglogic5/utils/BitCount.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace rl5 {

namespace {

constexpr std::size_t kBitsPerWord = 64ul;

constexpr std::uint32_t kNoIndex = 0xFFFFFFFFu;

// A dense index per distinct id of one unit's Linear groups and one bit per index, `words` per set. Ordinals
// are assigned in order per ObjectType and never reused, so a table per type over the unit's highest ordinal
// spans the ids the fragment ever assigned of that type (a converted rig's are 0..n-1): bounded by the
// fragment's own history, not by the id ceiling. `indices` holds the dense index of every id `index` was handed,
// in the order handed: a list's ids are looked up once, and a slice of it stands for the list from then on.
struct IdBits {
    Vector<n2io::ObjectType> types;
    Vector<Vector<std::uint32_t>> tables;
    Vector<std::uint32_t> indices;
    std::size_t numIds;
    std::size_t words;

    explicit IdBits(MemoryResource* memRes) :
        types{memRes},
        tables{memRes},
        indices{memRes},
        numIds{0ul},
        words{0ul} {
    }

    std::uint32_t& entry(PersistentId id) {
        std::size_t type = 0ul;
        while ((type < types.size()) && !(types[type] == id.objectType())) {
            ++type;
        }
        if (type == types.size()) {
            types.push_back(id.objectType());
            tables.emplace_back();
        }
        Vector<std::uint32_t>& table = tables[type];
        if (table.size() <= id.ordinal()) {
            table.resize(static_cast<std::size_t>(id.ordinal()) + 1ul, kNoIndex);
        }
        return table[id.ordinal()];
    }

    // Returns where the slice of `ids` starts in `indices`.
    std::size_t index(const Vector<PersistentId>& ids) {
        const std::size_t start = indices.size();
        for (const PersistentId id : ids) {
            std::uint32_t& at = entry(id);
            if (at == kNoIndex) {
                at = static_cast<std::uint32_t>(numIds++);
            }
            indices.push_back(at);
        }
        words = (numIds + kBitsPerWord - 1ul) / kBitsPerWord;
        return start;
    }

    void set(std::size_t start, std::size_t length, std::uint64_t* bits) const {
        for (std::size_t i = start; i < start + length; ++i) {
            const std::uint32_t at = indices[i];
            bits[at / kBitsPerWord] |= (std::uint64_t{1u} << (at % kBitsPerWord));
        }
    }
};

std::size_t unionSize(const std::uint64_t* a, const std::uint64_t* b, std::size_t words) {
    std::size_t numUnionBits = 0ul;
    for (std::size_t w = 0ul; w < words; ++w) {
        numUnionBits += numSetBits(a[w] | b[w]);
    }
    return numUnionBits;
}

bool disjoint(const std::uint64_t* a, const std::uint64_t* b, std::size_t words) {
    for (std::size_t w = 0ul; w < words; ++w) {
        if ((a[w] & b[w]) != 0u) {
            return false;
        }
    }
    return true;
}

}  // namespace

// A cluster is its head group's index with its members chained after it; `share[i * length + j]`, i < j, is the
// zero share two live heads would fuse at, infinite where they cannot (a joint in common, the table ceiling),
// recomputed for the merged head alone after every merge.
void fuseLinearGroups(Vector<JointGroupSource>* groups, bool quaternionRig, MemoryResource* memRes) {
    const double infinite = std::numeric_limits<double>::infinity();
    Vector<JointGroupSource>& input = *groups;
    const std::size_t length = input.size();
    IdBits columns{memRes};
    IdBits joints{memRes};
    std::size_t controlsLength = 0ul;
    std::size_t jointsLength = 0ul;
    for (const JointGroupSource& group : input) {
        if (group.kind == JointGroupKind::Linear) {
            controlsLength += group.controls.size();
            jointsLength += group.joints.size();
        }
    }
    columns.indices.reserve(controlsLength);
    joints.indices.reserve(jointsLength);
    // Per Linear group: where its controls' slice starts; its joints' slices follow one another in group order.
    Vector<std::size_t> columnsAt{length, std::size_t{0u}, memRes};
    for (std::size_t g = 0ul; g < length; ++g) {
        if (input[g].kind == JointGroupKind::Linear) {
            columnsAt[g] = columns.index(input[g].controls);
            joints.index(input[g].joints);
        }
    }
    Vector<std::uint64_t> columnBits{length * columns.words, std::uint64_t{0u}, memRes};
    Vector<std::uint64_t> jointBits{length * joints.words, std::uint64_t{0u}, memRes};
    Vector<std::size_t> rows{length, std::size_t{0u}, memRes};
    // Per head: the distinct columns of its cluster.
    Vector<std::size_t> width{length, std::size_t{0u}, memRes};
    Vector<std::uint64_t> authored{length, std::uint64_t{0u}, memRes};
    // A quaternion rig's scratch holds a quad per converted joint beside the rows, and indexes as uint16 too.
    Vector<std::size_t> scratch{length, std::size_t{0u}, memRes};
    Vector<std::size_t> next{length, kNoSourceIndex, memRes};
    Vector<std::size_t> last{length, kNoSourceIndex, memRes};
    Vector<std::uint8_t> eulerJoint{joints.numIds, std::uint8_t{0u}, memRes};
    std::size_t jointsAt = 0ul;
    for (std::size_t g = 0ul; g < length; ++g) {
        const JointGroupSource& group = input[g];
        if (group.kind != JointGroupKind::Linear) {
            continue;
        }
        columns.set(columnsAt[g], group.controls.size(), columnBits.data() + g * columns.words);
        joints.set(jointsAt, group.joints.size(), jointBits.data() + g * joints.words);
        width[g] = unionSize(columnBits.data() + g * columns.words, columnBits.data() + g * columns.words, columns.words);
        rows[g] = group.rows();
        authored[g] = rows[g];
        authored[g] *= group.controls.size();
        scratch[g] = rows[g];
        if (quaternionRig) {
            const std::uint32_t* const jointIndices = joints.indices.data() + jointsAt;
            // A joint's Euler rows convert as one quad per group they fall in (layOutStorage's rotationOf).
            for (std::size_t r = 0ul; r < group.joints.size(); ++r) {
                std::uint8_t& converted = eulerJoint[jointIndices[r]];
                if (isEulerFamily(group.attributes[r]) && (converted == 0u)) {
                    converted = 1u;
                    scratch[g] += 4ul;
                }
            }
            for (std::size_t r = 0ul; r < group.joints.size(); ++r) {
                eulerJoint[jointIndices[r]] = 0u;
            }
        }
        jointsAt += group.joints.size();
        last[g] = g;
    }
    // Every refusal is the same infinite share, so the cheaper go first: the bound and the scratch ceiling ahead of
    // the joints' bits, those ahead of counting the column union.
    const auto shareOf = [&](std::size_t i, std::size_t j) {
        // The fused columns are no fewer than the wider head's, and the zero share grows with them: a pair over the
        // cap at that count is over it at its own, whose union is then not counted.
        std::uint64_t atLeast = rows[i] + rows[j];
        atLeast *= std::max(width[i], width[j]);
        const std::uint64_t authoredBoth = authored[i] + authored[j];
        if ((atLeast >= authoredBoth) && ((atLeast - authoredBoth) * 100u > atLeast * kFusedZeroSharePercent)) {
            return infinite;
        }
        if ((scratch[i] + scratch[j] > kTableCeiling) ||
            !disjoint(jointBits.data() + i * joints.words, jointBits.data() + j * joints.words, joints.words)) {
            return infinite;
        }
        const std::size_t fusedColumns =
            unionSize(columnBits.data() + i * columns.words, columnBits.data() + j * columns.words, columns.words);
        if (fusedColumns > kTableCeiling) {
            return infinite;
        }
        std::uint64_t total = rows[i] + rows[j];
        total *= fusedColumns;
        const std::uint64_t zeros = total - authoredBoth;
        if (zeros * 100u > total * kFusedZeroSharePercent) {
            return infinite;
        }
        return static_cast<double>(zeros) / static_cast<double>(total);
    };
    Vector<double> share{length * length, infinite, memRes};
    for (std::size_t i = 0ul; i < length; ++i) {
        if (last[i] == kNoSourceIndex) {
            continue;
        }
        for (std::size_t j = i + 1ul; j < length; ++j) {
            if (last[j] != kNoSourceIndex) {
                share[i * length + j] = shareOf(i, j);
            }
        }
    }
    // Per row i: the j > i of its least finite share, the earliest of equal ones, kNoSourceIndex where none is finite.
    // The pair that fuses is the earliest row's partner among the least shares: the earliest pair of the least share.
    Vector<std::size_t> partner{length, kNoSourceIndex, memRes};
    const auto partnerIn = [&](std::size_t i) {
        std::size_t best = kNoSourceIndex;
        double least = infinite;
        const double* const row = share.data() + i * length;
        for (std::size_t j = i + 1ul; j < length; ++j) {
            if (row[j] < least) {
                least = row[j];
                best = j;
            }
        }
        return best;
    };
    for (std::size_t i = 0ul; i < length; ++i) {
        partner[i] = partnerIn(i);
    }
    std::size_t fused = 0ul;
    for (;;) {
        std::size_t into = kNoSourceIndex;
        double least = infinite;
        for (std::size_t i = 0ul; i < length; ++i) {
            if ((partner[i] != kNoSourceIndex) && (share[i * length + partner[i]] < least)) {
                least = share[i * length + partner[i]];
                into = i;
            }
        }
        if (into == kNoSourceIndex) {
            break;
        }
        const std::size_t from = partner[into];
        for (std::size_t w = 0ul; w < columns.words; ++w) {
            columnBits[into * columns.words + w] |= columnBits[from * columns.words + w];
        }
        for (std::size_t w = 0ul; w < joints.words; ++w) {
            jointBits[into * joints.words + w] |= jointBits[from * joints.words + w];
        }
        width[into] =
            unionSize(columnBits.data() + into * columns.words, columnBits.data() + into * columns.words, columns.words);
        rows[into] += rows[from];
        authored[into] += authored[from];
        scratch[into] += scratch[from];
        next[last[into]] = from;
        last[into] = last[from];
        last[from] = kNoSourceIndex;
        ++fused;
        for (std::size_t k = 0ul; k < length; ++k) {
            share[std::min(k, from) * length + std::max(k, from)] = infinite;
            if ((k != into) && (last[k] != kNoSourceIndex)) {
                share[std::min(k, into) * length + std::max(k, into)] = shareOf(into, k);
            }
        }
        // Rows `into` and `from` changed whole; an earlier row k changed in its columns `into` and `from` alone.
        partner[into] = partnerIn(into);
        partner[from] = kNoSourceIndex;
        for (std::size_t k = 0ul; k < into; ++k) {
            if ((partner[k] == into) || (partner[k] == from)) {
                partner[k] = partnerIn(k);
            } else {
                const double candidate = share[k * length + into];
                if ((candidate < infinite) && ((partner[k] == kNoSourceIndex) || (candidate < share[k * length + partner[k]]) ||
                                               ((candidate == share[k * length + partner[k]]) && (into < partner[k])))) {
                    partner[k] = into;
                }
            }
        }
        for (std::size_t k = into + 1ul; k < from; ++k) {
            if (partner[k] == from) {
                partner[k] = partnerIn(k);
            }
        }
    }
    if (fused == 0ul) {
        return;
    }
    Vector<JointGroupSource> result{memRes};
    result.reserve(length - fused);
    // The fused position of every distinct column, kNoSourceIndex outside the cluster being emitted.
    Vector<std::size_t> positionOf{columns.numIds, kNoSourceIndex, memRes};
    Vector<std::size_t> position{memRes};
    for (std::size_t g = 0ul; g < length; ++g) {
        if ((input[g].kind == JointGroupKind::Linear) && (last[g] == kNoSourceIndex)) {
            continue;
        }
        if (next[g] == kNoSourceIndex) {
            result.push_back(std::move(input[g]));
            continue;
        }
        result.emplace_back(memRes);
        JointGroupSource& target = result.back();
        target.kind = JointGroupKind::Linear;
        target.group = input[g].group;
        target.controls.reserve(width[g]);
        target.joints.reserve(rows[g]);
        target.attributes.reserve(rows[g]);
        std::size_t placesLength = 0ul;
        for (std::size_t m = g; m != kNoSourceIndex; m = next[m]) {
            placesLength += input[m].places.size();
        }
        target.places.reserve(placesLength);
        for (std::size_t m = g; m != kNoSourceIndex; m = next[m]) {
            const JointGroupSource& member = input[m];
            const std::uint32_t* const columnIndices = columns.indices.data() + columnsAt[m];
            position.clear();
            for (std::size_t c = 0ul; c < member.controls.size(); ++c) {
                std::size_t& at = positionOf[columnIndices[c]];
                if (at == kNoSourceIndex) {
                    at = target.controls.size();
                    target.controls.push_back(member.controls[c]);
                }
                position.push_back(at);
            }
            target.joints.insert(target.joints.end(), member.joints.begin(), member.joints.end());
            target.attributes.insert(target.attributes.end(), member.attributes.begin(), member.attributes.end());
            target.appendPlaces(member, ConstArrayView<std::size_t>{position});
        }
        for (std::size_t m = g; m != kNoSourceIndex; m = next[m]) {
            const std::uint32_t* const columnIndices = columns.indices.data() + columnsAt[m];
            for (std::size_t c = 0ul; c < input[m].controls.size(); ++c) {
                positionOf[columnIndices[c]] = kNoSourceIndex;
            }
        }
    }
    input = std::move(result);
}

}  // namespace rl5
