// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <carbon/Common.h>
#include <array>
#include <vector>
#include <string>
#include <map>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class HighFrequencyDatabaseDescription
{
public:
    HighFrequencyDatabaseDescription() = default;
    ~HighFrequencyDatabaseDescription() = default;

    // load json with ordered high frequency dna paths
    bool Load(const std::string &file);

    // A joints-only rig needs its own high-frequency DNAs. A full DNA declares blendshape channels
    // (782 for MetaHuman) that a joints-only rig does not have, and dnac2::Rig refuses that pairing,
    // so the caller must ask for the set matching the rig it is building.
    //
    // Defaults to the full set so that every existing caller keeps the behaviour it had.
    const std::vector<std::string>& GetOrderedHighFrequencyDnaPaths(bool withBlendshapes = true) const;

private:
    // [0] is the full set from "hf_dnas"; [1] is the joints-only set from "hf_dnas_joints_only" and is
    // empty for a description that does not carry one.
    std::array<std::vector<std::string>, 2> m_orderedHfDnaPaths;

};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
