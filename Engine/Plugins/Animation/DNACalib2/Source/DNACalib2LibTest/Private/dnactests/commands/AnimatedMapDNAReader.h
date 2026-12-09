// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/types/Aliases.h"
#include "dnactests/Defs.h"
#include "dnactests/commands/FakeDNACReader.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNA.h"

#include <cstdint>

namespace dnac2 {

class AnimatedMapDNAReader : public FakeDNACReader {
public:
    explicit AnimatedMapDNAReader(dnac2::MemoryResource* memRes = nullptr) :
        animatedMapNames{memRes},
        animatedMapIndicesPerLOD{memRes},
        animatedMapLODs{memRes},
        animatedMapInputIndices{memRes},
        animatedMapOutputIndices{memRes},
        animatedMapFromValues{memRes},
        animatedMapToValues{memRes},
        animatedMapSlopeValues{memRes},
        animatedMapCutValues{memRes} {

        lodCount = 2u;

        animatedMapNames.assign({{"animatedMap1", memRes},
                                 {"animatedMap2", memRes},
                                 {"animatedMap3", memRes},
                                 {"animatedMap4", memRes},
                                 {"animatedMap5", memRes}});
        animatedMapIndicesPerLOD.resize(lodCount);
        animatedMapIndicesPerLOD[0].assign({0u, 1u, 2u, 3u, 4u});
        animatedMapIndicesPerLOD[1].assign({0u, 2u, 3u});
        animatedMapLODs.assign({12u, 8u});
        animatedMapInputIndices.assign({1u, 263u, 21u, 320u, 2u, 20u, 319u, 3u, 21u, 320u, 4u, 5u});
        animatedMapOutputIndices.assign({0u, 0u, 0u, 0u, 1u, 1u, 1u, 2u, 2u, 2u, 3u, 4u});
        animatedMapCutValues.assign({0.0f, 0.0f, 0.0f, -0.066667f, 0.0f, 0.0f, -0.1f, 0.0f, 0.0f, -0.1f, -0.333333f, -0.333333f});
        animatedMapSlopeValues.assign({1.0f, -1.0f, 1.0f, 0.266667f, 1.0f, 0.5f, 0.4f, 1.0f, 0.5f, 0.4f, 1.333333f, 1.333333f});
        animatedMapFromValues.assign({0.0f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, 0.25f, 0.0f, 0.0f, 0.25f, 0.25f, 0.25f});
        animatedMapToValues.assign({1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f});
    }

    ~AnimatedMapDNAReader();

    std::uint16_t getLODCount() const override {
        return lodCount;
    }

    std::uint16_t getAnimatedMapCount() const override {
        return static_cast<std::uint16_t>(animatedMapNames.size());
    }

    dnac2::StringView getAnimatedMapName(std::uint16_t index) const override {
        return dnac2::StringView{animatedMapNames[index]};
    }

    dnac2::ConstArrayView<std::uint16_t> getAnimatedMapIndicesForLOD(std::uint16_t lod) const override {
        if (lod < getLODCount()) {
            return dnac2::ConstArrayView<std::uint16_t>{animatedMapIndicesPerLOD[lod]};
        }
        return {};
    }

    dnac2::ConstArrayView<std::uint16_t> getAnimatedMapLODs() const override {
        return dnac2::ConstArrayView<std::uint16_t>{animatedMapLODs};
    }

    dnac2::ConstArrayView<std::uint16_t> getAnimatedMapInputIndices() const override {
        return dnac2::ConstArrayView<std::uint16_t>{animatedMapInputIndices};
    }

    dnac2::ConstArrayView<std::uint16_t> getAnimatedMapOutputIndices() const override {
        return dnac2::ConstArrayView<std::uint16_t>{animatedMapOutputIndices};
    }

    dnac2::ConstArrayView<float> getAnimatedMapFromValues() const override {
        return dnac2::ConstArrayView<float>{animatedMapFromValues};
    }

    dnac2::ConstArrayView<float> getAnimatedMapToValues() const override {
        return dnac2::ConstArrayView<float>{animatedMapToValues};
    }

    dnac2::ConstArrayView<float> getAnimatedMapSlopeValues() const override {
        return dnac2::ConstArrayView<float>{animatedMapSlopeValues};
    }

    dnac2::ConstArrayView<float> getAnimatedMapCutValues() const override {
        return dnac2::ConstArrayView<float>{animatedMapCutValues};
    }

private:
    std::uint16_t lodCount;
    dnac2::Vector<dnac2::String<char>> animatedMapNames;

    dnac2::Matrix<std::uint16_t> animatedMapIndicesPerLOD;
    dnac2::Vector<std::uint16_t> animatedMapLODs;
    dnac2::Vector<std::uint16_t> animatedMapInputIndices;
    dnac2::Vector<std::uint16_t> animatedMapOutputIndices;
    dnac2::Vector<float> animatedMapFromValues;
    dnac2::Vector<float> animatedMapToValues;
    dnac2::Vector<float> animatedMapSlopeValues;
    dnac2::Vector<float> animatedMapCutValues;
};

}  // namespace dnac2
