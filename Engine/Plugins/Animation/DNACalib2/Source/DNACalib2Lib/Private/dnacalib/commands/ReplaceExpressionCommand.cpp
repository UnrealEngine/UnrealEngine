// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/commands/ReplaceExpressionCommand.h"

#include "dnacalib/CommandImplBase.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNACalibDNAReaderImpl.h"
#include "dnacalib/rig/Rig.h"

#include <cassert>
#include <cstddef>
#include <cstdint>

namespace dnac2 {

class ReplaceExpressionCommand::Impl : public CommandImplBase<Impl> {
private:
    using Super = CommandImplBase<Impl>;

    struct Vector3SoA {
        Vector<float> xs;
        Vector<float> ys;
        Vector<float> zs;

        explicit Vector3SoA(MemoryResource* memRes) :
            xs{memRes},
            ys{memRes},
            zs{memRes} {
        }

        bool empty() const {
            return (xs.empty() && ys.empty() && zs.empty());
        }
    };

    struct Sculpt {
        std::uint16_t meshIndex;
        Vector3SoA vertices;

        Sculpt(std::uint16_t meshIndex_, MemoryResource* memRes) :
            meshIndex{meshIndex_},
            vertices{memRes} {
        }
    };

    struct ExpressionPatch {
        struct Phase {
            Vector<Sculpt> sculpts;
            Vector3SoA jointTranslations;
            Vector3SoA jointRotations;
            Vector3SoA jointScales;
            std::uint16_t phase;

            explicit Phase(MemoryResource* memRes) :
                sculpts{memRes},
                jointTranslations{memRes},
                jointRotations{memRes},
                jointScales{memRes},
                phase{} {
            }

            bool hasJoints() const {
                return (!jointTranslations.empty() || !jointRotations.empty() || !jointScales.empty());
            }
        };

        std::uint16_t index;
        Vector<Phase> phases;

        explicit ExpressionPatch(MemoryResource* memRes) :
            index{},
            phases{memRes} {
        }
    };

public:
    explicit Impl(MemoryResource* memRes_) :
        Super{memRes_},
        rigDefinitionReader{nullptr},
        expressionPatches{memRes_} {
    }

    void setRigDefinition(const RigDefinitionReader* reader) {
        rigDefinitionReader = reader;
    }

    void replaceSculpt(std::uint16_t expressionIndex,
                       std::uint16_t phase,
                       std::uint16_t meshIndex,
                       ConstArrayView<Vector3> vertices) {
        Sculpt sculpt{meshIndex, getMemoryResource()};
        sculpt.vertices.xs.reserve(vertices.size());
        sculpt.vertices.ys.reserve(vertices.size());
        sculpt.vertices.zs.reserve(vertices.size());
        for (std::size_t i = {}; i < vertices.size(); ++i) {
            sculpt.vertices.xs.push_back(vertices[i].x);
            sculpt.vertices.ys.push_back(vertices[i].y);
            sculpt.vertices.zs.push_back(vertices[i].z);
        }
        auto& patch = getOrCreatePatch(expressionIndex, phase);
        insertSculpt(std::move(sculpt), patch);
    }

    void replaceSculpt(std::uint16_t expressionIndex,
                       std::uint16_t phase,
                       std::uint16_t meshIndex,
                       ConstArrayView<float> vertexXs,
                       ConstArrayView<float> vertexYs,
                       ConstArrayView<float> vertexZs) {
        Sculpt sculpt{meshIndex, getMemoryResource()};
        sculpt.vertices.xs.assign(vertexXs.begin(), vertexXs.end());
        sculpt.vertices.ys.assign(vertexYs.begin(), vertexYs.end());
        sculpt.vertices.zs.assign(vertexZs.begin(), vertexZs.end());
        auto& patch = getOrCreatePatch(expressionIndex, phase);
        insertSculpt(std::move(sculpt), patch);
    }

    void replaceJoints(std::uint16_t expressionIndex,
                       std::uint16_t phase,
                       ConstArrayView<Vector3> translations,
                       ConstArrayView<Vector3> rotations,
                       ConstArrayView<Vector3> scales) {
        auto& patch = getOrCreatePatch(expressionIndex, phase);

        // Data is copied in three different loops, because error checking on
        // matching sizes etc. is done later

        patch.jointTranslations.xs.reserve(translations.size());
        patch.jointTranslations.ys.reserve(translations.size());
        patch.jointTranslations.zs.reserve(translations.size());
        for (const auto& t : translations) {
            patch.jointTranslations.xs.push_back(t.x);
            patch.jointTranslations.ys.push_back(t.y);
            patch.jointTranslations.zs.push_back(t.z);
        }

        patch.jointRotations.xs.reserve(rotations.size());
        patch.jointRotations.ys.reserve(rotations.size());
        patch.jointRotations.zs.reserve(rotations.size());
        for (const auto& r : rotations) {
            patch.jointRotations.xs.push_back(r.x);
            patch.jointRotations.ys.push_back(r.y);
            patch.jointRotations.zs.push_back(r.z);
        }

        patch.jointScales.xs.reserve(scales.size());
        patch.jointScales.ys.reserve(scales.size());
        patch.jointScales.zs.reserve(scales.size());
        for (const auto& s : scales) {
            patch.jointScales.xs.push_back(s.x);
            patch.jointScales.ys.push_back(s.y);
            patch.jointScales.zs.push_back(s.z);
        }
    }

    void replaceJoints(std::uint16_t expressionIndex,
                       std::uint16_t phase,
                       ConstArrayView<float> translationXs,
                       ConstArrayView<float> translationYs,
                       ConstArrayView<float> translationZs,
                       ConstArrayView<float> rotationXs,
                       ConstArrayView<float> rotationYs,
                       ConstArrayView<float> rotationZs,
                       ConstArrayView<float> scaleXs,
                       ConstArrayView<float> scaleYs,
                       ConstArrayView<float> scaleZs) {
        auto& patch = getOrCreatePatch(expressionIndex, phase);

        patch.jointTranslations.xs.assign(translationXs.begin(), translationXs.end());
        patch.jointTranslations.ys.assign(translationYs.begin(), translationYs.end());
        patch.jointTranslations.zs.assign(translationZs.begin(), translationZs.end());

        patch.jointRotations.xs.assign(rotationXs.begin(), rotationXs.end());
        patch.jointRotations.ys.assign(rotationYs.begin(), rotationYs.end());
        patch.jointRotations.zs.assign(rotationZs.begin(), rotationZs.end());

        patch.jointScales.xs.assign(scaleXs.begin(), scaleXs.end());
        patch.jointScales.ys.assign(scaleYs.begin(), scaleYs.end());
        patch.jointScales.zs.assign(scaleZs.begin(), scaleZs.end());
    }

    void run(DNACalibDNAReaderImpl* output) {
        auto rig = makeScoped<Rig>(rigDefinitionReader, output, getMemoryResource());
        if (!sc::Status::isOk()) {
            return;
        }
        for (const auto& patch : expressionPatches) {
            const auto expressionIndex = patch.index;
            for (const auto& patchPhase : patch.phases) {
                if (patchPhase.hasJoints()) {
                    rig->setJointsAbsolute(expressionIndex,
                                           patchPhase.phase,
                                           ConstArrayView<float>{patchPhase.jointTranslations.xs},
                                           ConstArrayView<float>{patchPhase.jointTranslations.ys},
                                           ConstArrayView<float>{patchPhase.jointTranslations.zs},
                                           ConstArrayView<float>{patchPhase.jointRotations.xs},
                                           ConstArrayView<float>{patchPhase.jointRotations.ys},
                                           ConstArrayView<float>{patchPhase.jointRotations.zs},
                                           ConstArrayView<float>{patchPhase.jointScales.xs},
                                           ConstArrayView<float>{patchPhase.jointScales.ys},
                                           ConstArrayView<float>{patchPhase.jointScales.zs});
                }
                for (const auto& sculpt : patchPhase.sculpts) {
                    rig->setSculpt(expressionIndex,
                                   patchPhase.phase,
                                   sculpt.meshIndex,
                                   ConstArrayView<float>{sculpt.vertices.xs},
                                   ConstArrayView<float>{sculpt.vertices.ys},
                                   ConstArrayView<float>{sculpt.vertices.zs});
                }
            }
        }
        rig->calculateExpressions();
        rig->exportDNA(output);
    }

private:
    ExpressionPatch::Phase& getOrCreatePatch(std::uint16_t expressionIndex, std::uint16_t phase) {
        for (auto& patch : expressionPatches) {
            if (patch.index == expressionIndex) {
                for (auto& patchPhase : patch.phases) {
                    if (patchPhase.phase == phase) {
                        return patchPhase;
                    }
                }
                patch.phases.emplace_back(getMemoryResource());
                auto& patchPhase = patch.phases.back();
                patchPhase.phase = phase;
                return patchPhase;
            }
        }

        expressionPatches.emplace_back(getMemoryResource());
        auto& patch = expressionPatches.back();
        patch.index = expressionIndex;
        patch.phases.emplace_back(getMemoryResource());
        auto& patchPhase = patch.phases.back();
        patchPhase.phase = phase;
        return patchPhase;
    }

    void insertSculpt(Sculpt&& sculpt, ExpressionPatch::Phase& patchPhase) {
        for (auto& existing : patchPhase.sculpts) {
            if (existing.meshIndex == sculpt.meshIndex) {
                existing = std::move(sculpt);
                return;
            }
        }
        patchPhase.sculpts.push_back(std::move(sculpt));
    }

private:
    const RigDefinitionReader* rigDefinitionReader;
    Vector<ExpressionPatch> expressionPatches;
};

ReplaceExpressionCommand::ReplaceExpressionCommand(MemoryResource* memRes) :
    pImpl{makeScoped<Impl>(memRes)} {
}

ReplaceExpressionCommand::ReplaceExpressionCommand(const RigDefinitionReader* reader, MemoryResource* memRes) :
    pImpl{makeScoped<Impl>(memRes)} {

    pImpl->setRigDefinition(reader);
}

ReplaceExpressionCommand::~ReplaceExpressionCommand() = default;
ReplaceExpressionCommand::ReplaceExpressionCommand(ReplaceExpressionCommand&&) = default;
ReplaceExpressionCommand& ReplaceExpressionCommand::operator=(ReplaceExpressionCommand&&) = default;

void ReplaceExpressionCommand::setRigDefinition(const RigDefinitionReader* reader) {
    pImpl->setRigDefinition(reader);
}

void ReplaceExpressionCommand::replaceSculpt(std::uint16_t expressionIndex,
                                             std::uint16_t phase,
                                             std::uint16_t meshIndex,
                                             ConstArrayView<Vector3> vertices) {
    pImpl->replaceSculpt(expressionIndex, phase, meshIndex, vertices);
}

void ReplaceExpressionCommand::replaceSculpt(std::uint16_t expressionIndex,
                                             std::uint16_t phase,
                                             std::uint16_t meshIndex,
                                             ConstArrayView<float> vertexXs,
                                             ConstArrayView<float> vertexYs,
                                             ConstArrayView<float> vertexZs) {
    pImpl->replaceSculpt(expressionIndex, phase, meshIndex, vertexXs, vertexYs, vertexZs);
}

void ReplaceExpressionCommand::replaceJoints(std::uint16_t expressionIndex,
                                             std::uint16_t phase,
                                             ConstArrayView<Vector3> translations,
                                             ConstArrayView<Vector3> rotations,
                                             ConstArrayView<Vector3> scales) {
    pImpl->replaceJoints(expressionIndex, phase, translations, rotations, scales);
}

void ReplaceExpressionCommand::replaceJoints(std::uint16_t expressionIndex,
                                             std::uint16_t phase,
                                             ConstArrayView<float> translationXs,
                                             ConstArrayView<float> translationYs,
                                             ConstArrayView<float> translationZs,
                                             ConstArrayView<float> rotationXs,
                                             ConstArrayView<float> rotationYs,
                                             ConstArrayView<float> rotationZs,
                                             ConstArrayView<float> scaleXs,
                                             ConstArrayView<float> scaleYs,
                                             ConstArrayView<float> scaleZs) {
    pImpl->replaceJoints(expressionIndex,
                         phase,
                         translationXs,
                         translationYs,
                         translationZs,
                         rotationXs,
                         rotationYs,
                         rotationZs,
                         scaleXs,
                         scaleYs,
                         scaleZs);
}

void ReplaceExpressionCommand::run(DNACalibDNAReader* output) {
    pImpl->run(static_cast<DNACalibDNAReaderImpl*>(output));
}

}  // namespace dnac2
