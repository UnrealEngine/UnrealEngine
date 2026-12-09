// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Command.h"
#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

#include <cstdint>

namespace dnac2 {

class DNACalibDNAReader;

class DNAC2API_TYPE ReplaceExpressionCommand : public Command {
public:
    DNAC2API_MEMBER explicit ReplaceExpressionCommand(MemoryResource* memRes = nullptr);
    DNAC2API_MEMBER explicit ReplaceExpressionCommand(const RigDefinitionReader* reader, MemoryResource* memRes = nullptr);

    DNAC2API_MEMBER ~ReplaceExpressionCommand();

    ReplaceExpressionCommand(const ReplaceExpressionCommand&) = delete;
    ReplaceExpressionCommand& operator=(const ReplaceExpressionCommand&) = delete;

    DNAC2API_MEMBER ReplaceExpressionCommand(ReplaceExpressionCommand&&);
    DNAC2API_MEMBER ReplaceExpressionCommand& operator=(ReplaceExpressionCommand&&);

    DNAC2API_MEMBER void setRigDefinition(const RigDefinitionReader* reader);
    DNAC2API_MEMBER void replaceSculpt(std::uint16_t expressionIndex,
                                       std::uint16_t phase,
                                       std::uint16_t meshIndex,
                                       ConstArrayView<Vector3> vertices);
    DNAC2API_MEMBER void replaceSculpt(std::uint16_t expressionIndex,
                                       std::uint16_t phase,
                                       std::uint16_t meshIndex,
                                       ConstArrayView<float> vertexXs,
                                       ConstArrayView<float> vertexYs,
                                       ConstArrayView<float> vertexZs);
    DNAC2API_MEMBER void replaceJoints(std::uint16_t expressionIndex,
                                       std::uint16_t phase,
                                       ConstArrayView<Vector3> translations,
                                       ConstArrayView<Vector3> rotations,
                                       ConstArrayView<Vector3> scale);
    DNAC2API_MEMBER void replaceJoints(std::uint16_t expressionIndex,
                                       std::uint16_t phase,
                                       ConstArrayView<float> translationXs,
                                       ConstArrayView<float> translationYs,
                                       ConstArrayView<float> translationZs,
                                       ConstArrayView<float> rotationXs,
                                       ConstArrayView<float> rotationYs,
                                       ConstArrayView<float> rotationZs,
                                       ConstArrayView<float> scaleXs,
                                       ConstArrayView<float> scaleYs,
                                       ConstArrayView<float> scaleZs);
    DNAC2API_MEMBER void run(DNACalibDNAReader* output) override;

private:
    class Impl;
    ScopedPtr<Impl> pImpl;
};

}  // namespace dnac2
