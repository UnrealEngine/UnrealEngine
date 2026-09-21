// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/conditionaltable/ConditionalTable.h"

#include <cstddef>
#include <cstdint>

namespace rl4 {

// Shared ConditionalTable check for every producer (AnimatedMaps, Controls' GUI-to-raw mapping, ...); bounds
// differ per producer, so the caller passes inputBound/outputBound.
// The derived members (rowCount, intervalsRemaining, rangeMaps) are deserialized RAW on the restore path,
// bypassing the ctor that would compute them consistently - so this validates STRUCTURE (parallel-array
// lengths vs rowCount, range-map row references), not just index values.
// rangeMaps are validated even for forward-only producers: a snapshot carries them regardless, and gating on
// "nobody calls calculateReverse on this table today" would leave a landmine for the first caller who does.
struct ConditionalTableValidator {
    static bool validate(const ConditionalTable& table, std::size_t inputBound, std::size_t outputBound) {
        const std::size_t rowCount = static_cast<std::size_t>(table.rowCount);

        // fill_n(outputs, outputCount, 0) / fill_n(inputs, inputCount, 0) must fit the destination buffers.
        if (table.outputCount > outputBound) {
            return false;
        }
        if (table.inputCount > inputBound) {
            return false;
        }

        // Every parallel array the row loops subscript for row < rowCount must actually hold rowCount entries; on
        // restore the deserialized rowCount member is independent of the arrays. Together with the per-row skip
        // bound below, this makes calculateForward's `row += intervalsRemaining[row]` interval skip safe.
        if ((table.inputIndices.size() < rowCount) || (table.outputIndices.size() < rowCount) ||
            (table.fromValues.size() < rowCount) || (table.toValues.size() < rowCount) || (table.slopeValues.size() < rowCount) ||
            (table.cutValues.size() < rowCount) || (table.intervalsRemaining.size() < rowCount)) {
            return false;
        }

        // Index values must fit the runtime buffers the forward/reverse paths read and write.
        for (std::size_t row = 0ul; row < rowCount; ++row) {
            if (table.inputIndices[row] >= inputBound) {
                return false;
            }
            if (table.outputIndices[row] >= outputBound) {
                return false;
            }
            // The forward loop's interval skip (`row = uint16(row + intervalsRemaining[row])`) truncates to
            // uint16, so an oversized skip wraps the cursor BACKWARD and the loop revisits rows forever - a
            // hostile snapshot passing every bound above still hangs calculate(). The
            // builder's skips always land inside the current interval, i.e. within the table.
            if (static_cast<std::size_t>(table.intervalsRemaining[row]) > (rowCount - 1ul - row)) {
                return false;
            }
        }

        // calculateReverse subscripts every table row a range map references; empty range maps are legitimate,
        // but each referenced row must be < rowCount.
        for (const auto& map : table.rangeMaps) {
            for (const auto& range : map.ranges) {
                for (const auto rowRef : range.rows) {
                    if (static_cast<std::size_t>(rowRef) >= rowCount) {
                        return false;
                    }
                }
            }
        }

        return true;
    }
};

}  // namespace rl4
