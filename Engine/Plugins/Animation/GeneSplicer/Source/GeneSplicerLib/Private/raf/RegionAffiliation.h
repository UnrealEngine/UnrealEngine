// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "raf/TypeDefs.h"
#include "raf/types/SerializationTypes.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <array>
#include <cstdint>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace raf {

struct RawRegionAffiliation {
    Vector<std::uint16_t> regionIndices;
    Vector<float> values;

    explicit RawRegionAffiliation(MemoryResource* memRes) :
        regionIndices{memRes},
        values{memRes} {
    }

    template<typename TUInt16Container, typename TFloatContainer>
    RawRegionAffiliation(const TUInt16Container& regionIndices_, const TFloatContainer& values_, MemoryResource* memRes) :
        regionIndices{regionIndices_.size(), 0u, memRes},
        values{values_.size(), 0.0f, memRes} {
        assert(regionIndices_.size() == values_.size());
        std::copy(regionIndices_.cbegin(), regionIndices_.cend(), regionIndices.begin());
        std::copy(values_.cbegin(), values_.cend(), values.begin());
    }

    template<class Archive>
    void serialize(Archive& archive) {
        auto version = static_cast<Version*>(archive.getUserData());

        if (version->matches(1, 0)) {
            archive(values, regionIndices);
        } else if (version->matches(1, 1)) {
            archive(regionIndices, values);
        }
    }
};

struct RegionAffiliation {
    Signature<3> signature{{'R', 'A', 'F'}};
    Version version{1, 1};
    Matrix<RawRegionAffiliation> vertexRegions;
    Vector<RawRegionAffiliation> jointRegions;
    Vector<String<char>> regionNames;
    Signature<3> eof{{'F', 'A', 'R'}};

    explicit RegionAffiliation(MemoryResource* memRes) :
        vertexRegions{memRes},
        jointRegions{memRes},
        regionNames{memRes} {
    }

    // Validates the semantic invariants that deserialization does not enforce: every vertex/joint entry must
    // pair one region index with one affiliation value, every region index must reference an existing
    // region, and no table - the meshes, the joints, the regions, the regions of one entry - may hold more
    // than the 65535 entries that the 16-bit counts of the reader and writer interfaces state. A crafted file
    // can violate these, so consumers that zip the two arrays, index by region or walk a table by its count
    // must not be handed data that fails this check.
    bool isValid() const {
        const std::size_t regionCount = regionNames.size();
        const std::size_t countLimit = std::numeric_limits<std::uint16_t>::max();
        if ((vertexRegions.size() > countLimit) || (jointRegions.size() > countLimit) || (regionCount > countLimit)) {
            return false;
        }

        auto entryValid = [regionCount](const RawRegionAffiliation& entry) {
            if ((entry.regionIndices.size() != entry.values.size()) ||
                (entry.regionIndices.size() > std::numeric_limits<std::uint16_t>::max())) {
                return false;
            }
            for (std::size_t i = 0u; i < entry.regionIndices.size(); ++i) {
                if (entry.regionIndices[i] >= regionCount) {
                    return false;
                }
            }
            return true;
        };

        for (std::size_t meshIdx = 0u; meshIdx < vertexRegions.size(); ++meshIdx) {
            const auto& mesh = vertexRegions[meshIdx];
            for (std::size_t vtxIdx = 0u; vtxIdx < mesh.size(); ++vtxIdx) {
                if (!entryValid(mesh[vtxIdx])) {
                    return false;
                }
            }
        }
        for (std::size_t jntIdx = 0u; jntIdx < jointRegions.size(); ++jntIdx) {
            if (!entryValid(jointRegions[jntIdx])) {
                return false;
            }
        }
        return true;
    }

    template<class Archive>
    void load(Archive& archive) {
        archive(signature, version);
        if (!signature.matches()) {
            return;
        }

        auto oldUserData = archive.getUserData();
        archive.setUserData(&version);

        if (version.matches(1, 0)) {
            std::uint16_t regionCount = {};
            archive(vertexRegions, jointRegions, regionCount, eof);
            regionNames.resize(regionCount);
        } else if (version.matches(1, 1)) {
            archive(vertexRegions, jointRegions, regionNames, eof);
        }

        archive.setUserData(oldUserData);
    }

    template<class Archive>
    void save(Archive& archive) {
        archive(signature, version);

        auto oldUserData = archive.getUserData();
        archive.setUserData(&version);

        if (version.matches(1, 0)) {
            auto regionCount = static_cast<std::uint16_t>(regionNames.size());
            archive(vertexRegions, jointRegions, regionCount, eof);
        } else if (version.matches(1, 1)) {
            archive(vertexRegions, jointRegions, regionNames, eof);
        }

        archive.setUserData(oldUserData);
    }
};

}  // namespace raf
