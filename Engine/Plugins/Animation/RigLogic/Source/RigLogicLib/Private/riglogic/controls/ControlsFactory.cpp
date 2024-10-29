// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic/controls/ControlsFactory.h"

#include "riglogic/TypeDefs.h"
#include "riglogic/conditionaltable/ConditionalTable.h"
#include "riglogic/controls/Controls.h"
#include "riglogic/controls/instances/StandardControlsInputInstance.h"
#include "riglogic/psdmatrix/PSDMatrix.h"
#include "riglogic/riglogic/Configuration.h"
#include "riglogic/riglogic/RigMetrics.h"
#include "riglogic/utils/Extd.h"

#include <cstdint>

namespace rl4 {

static ControlsInputInstance::Factory createInstanceFactory(const Configuration&  /*unused*/,
                                                            std::uint16_t guiControlCount,
                                                            std::uint16_t rawControlCount,
                                                            std::uint16_t psdControlCount,
                                                            std::uint16_t mlControlCount,
                                                            std::uint16_t rbfControlCount) {
    return [ = ](ConstArrayView<float> initialValues, MemoryResource* memRes) {
               auto factory = UniqueInstance<StandardControlsInputInstance, ControlsInputInstance>::with(memRes);
               return factory.create(guiControlCount,
                                     rawControlCount,
                                     psdControlCount,
                                     mlControlCount,
                                     rbfControlCount,
                                     initialValues,
                                     memRes);
    };
}

Controls::Pointer ControlsFactory::create(const Configuration& config, const RigMetrics& metrics, MemoryResource* memRes) {
    auto instanceFactory = createInstanceFactory(config,
                                                 metrics.guiControlCount,
                                                 metrics.rawControlCount,
                                                 metrics.psdControlCount,
                                                 metrics.mlControlCount,
                                                 metrics.rbfControlCount);
    return UniqueInstance<Controls>::with(memRes).create(ConditionalTable{memRes},
                                                         PSDMatrix{memRes},
                                                         Vector<float>{memRes},
                                                         instanceFactory);
}

Controls::Pointer ControlsFactory::create(const Configuration& config, const dna::Reader* reader, MemoryResource* memRes) {
    Vector<std::uint16_t> inputIndices{memRes};
    Vector<std::uint16_t> outputIndices{memRes};
    Vector<float> fromValues{memRes};
    Vector<float> toValues{memRes};
    Vector<float> slopeValues{memRes};
    Vector<float> cutValues{memRes};
    extd::copy(reader->getGUIToRawInputIndices(), inputIndices);
    extd::copy(reader->getGUIToRawOutputIndices(), outputIndices);
    extd::copy(reader->getGUIToRawFromValues(), fromValues);
    extd::copy(reader->getGUIToRawToValues(), toValues);
    extd::copy(reader->getGUIToRawSlopeValues(), slopeValues);
    extd::copy(reader->getGUIToRawCutValues(), cutValues);
    // DNAs may contain these parameters in reverse order
    // i.e. the `from` value is actually larger than the `to` value
    assert(fromValues.size() == toValues.size());
    for (std::size_t i = 0ul; i < fromValues.size(); ++i) {
        if (fromValues[i] > toValues[i]) {
            std::swap(fromValues[i], toValues[i]);
        }
    }

    const auto guiControlCount = reader->getGUIControlCount();
    const auto rawControlCount = reader->getRawControlCount();
    const auto psdControlCount = reader->getPSDCount();
    const auto mlControlCount = reader->getMLControlCount();
    const auto rbfControlCount = reader->getRBFPoseControlCount();

    ConditionalTable conditionals{std::move(inputIndices),
                                  std::move(outputIndices),
                                  std::move(fromValues),
                                  std::move(toValues),
                                  std::move(slopeValues),
                                  std::move(cutValues),
                                  guiControlCount,
                                  rawControlCount,
                                  memRes};

    Vector<std::uint16_t> psdRows{memRes};
    Vector<std::uint16_t> psdColumns{memRes};
    Vector<float> psdValues{memRes};
    extd::copy(reader->getPSDRowIndices(), psdRows);
    extd::copy(reader->getPSDColumnIndices(), psdColumns);
    extd::copy(reader->getPSDValues(), psdValues);
    PSDMatrix psds{psdControlCount,
                   std::move(psdRows),
                   std::move(psdColumns),
                   std::move(psdValues)};

    auto endsWith = [](StringView str, StringView suffix) {
            #if __cplusplus >= 201402L || (defined(_MSC_VER) && _MSC_VER >= 1900)
                return (suffix.size() <= str.size()) && std::equal(extd::advanced(str.begin(), str.size() - suffix.size()),
                                                                   str.end(),
                                                                   suffix.begin(),
                                                                   suffix.end());
            #else
                return (suffix.size() <= str.size()) && std::equal(extd::advanced(str.begin(), str.size() - suffix.size()),
                                                                   str.end(),
                                                                   suffix.begin());
            #endif
        };
    auto makeSuffix = [](const char* str) {
            return StringView{str, std::strlen(str)};
        };
    const auto qwSuffix = makeSuffix(".w");
    const auto controlCount = (static_cast<std::size_t>(rawControlCount) +
                               static_cast<std::size_t>(psdControlCount) +
                               static_cast<std::size_t>(mlControlCount) +
                               static_cast<std::size_t>(rbfControlCount));
    Vector<float> initialValues{controlCount, {}, memRes};
    for (std::uint16_t solverIndex = {}; solverIndex < reader->getRBFSolverCount(); ++solverIndex) {
        const auto solverRawControlIndices = reader->getRBFSolverRawControlIndices(solverIndex);
        for (const auto rawControlIndex : solverRawControlIndices) {
            const auto rawControlName = reader->getRawControlName(rawControlIndex);
            if (endsWith(rawControlName, qwSuffix)) {
                initialValues[rawControlIndex] = 1.0f;
            }
        }
    }

    auto instanceFactory = createInstanceFactory(config,
                                                 guiControlCount,
                                                 rawControlCount,
                                                 psdControlCount,
                                                 mlControlCount,
                                                 rbfControlCount);

    return UniqueInstance<Controls>::with(memRes).create(std::move(conditionals),
                                                         std::move(psds),
                                                         std::move(initialValues),
                                                         instanceFactory);
}

}  // namespace rl4
