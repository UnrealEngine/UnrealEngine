// Copyright Epic Games, Inc. All Rights Reserved.

#include "dna/types/CoordinateSystemConverter.h"

#include "dna/Configuration.h"
#include "dna/DNA.h"
#include "dna/utils/Extd.h"
#include "dna/utils/Macros.h"

namespace dna {

static tdm::frad fromAngles(float angle, RotationUnit rotationUnit) {
    return (rotationUnit == RotationUnit::degrees) ? tdm::frad{tdm::fdeg{angle}} : tdm::frad{angle};
}

static float toAngles(tdm::frad angle, dna::RotationUnit rotationUnit) {
    return (rotationUnit == RotationUnit::degrees) ? tdm::fdeg{angle}.value : angle.value;
}

static void defragmentJointGroup(AlignedDynArray<float>& values,
                                 DynArray<std::uint16_t>& inputIndices,
                                 DynArray<std::uint16_t>& outputIndices,
                                 DynArray<std::uint16_t>& lods) {
    auto hasNonZeroDeltasInColumnUntilRow = [&](std::uint32_t col, std::uint32_t colCount, std::uint32_t rowCount) {
        for (std::uint32_t ri = {}; ri < rowCount; ++ri) {
            if (values[ri * colCount + col] != 0.0f) {
                return true;
            }
        }
        return false;
    };

    auto hasNonZeroDeltasInRowUntilColumn = [&](std::uint32_t row, std::uint32_t /*unused*/, std::uint32_t colCount) {
        for (std::uint32_t ci = {}; ci < colCount; ++ci) {
            if (values[row * colCount + ci] != 0.0f) {
                return true;
            }
        }
        return false;
    };

    auto deleteColumn = [&values, &inputIndices](std::uint32_t column) {
        const auto colCount = static_cast<std::uint32_t>(inputIndices.size());
        const auto rowCount = static_cast<std::uint32_t>(values.size() / colCount);
        std::uint32_t dstIndex = {};
        for (std::uint32_t ri = {}; ri < rowCount; ++ri) {
            for (std::uint32_t ci = {}; ci < colCount; ++ci) {
                if (ci != column) {
                    const auto i = ri * colCount + ci;
                    values[dstIndex++] = values[i];
                }
            }
        }
        values.resize(values.size() - rowCount);
        extd::filter(inputIndices, [column](std::uint16_t /*unused*/, std::size_t index) { return index != column; });
    };

    auto deleteRow = [&values, &inputIndices, &outputIndices](std::uint32_t row) {
        const auto colCount = static_cast<std::uint32_t>(inputIndices.size());
        for (std::uint32_t i = (row * colCount); i < (values.size() - colCount); ++i) {
            values[i] = values[i + colCount];
        }
        values.resize(values.size() - colCount);
        extd::filter(outputIndices, [row](std::uint16_t /*unused*/, std::size_t index) { return index != row; });
    };

    auto purgeEmptyColumns = [&]() {
        auto colCount = static_cast<std::uint32_t>(inputIndices.size());
        const auto rowCount = static_cast<std::uint32_t>(values.size() / std::max(colCount, 1u));
        for (std::uint32_t col = (colCount - 1u); col != static_cast<std::uint32_t>(-1); --col) {
            if (!hasNonZeroDeltasInColumnUntilRow(col, colCount, rowCount)) {
                deleteColumn(col);
                --colCount;
            }
        }
    };

    auto purgeEmptyRows = [&]() {
        const auto colCount = static_cast<std::uint32_t>(inputIndices.size());
        auto rowCount = static_cast<std::uint32_t>(values.size() / std::max(colCount, 1u));
        for (std::uint32_t row = (rowCount - 1u); row != static_cast<std::uint32_t>(-1); --row) {
            if (!hasNonZeroDeltasInRowUntilColumn(row, rowCount, colCount)) {
                deleteRow(row);
                --rowCount;
                for (std::uint16_t lod = {}; lod < static_cast<std::uint16_t>(lods.size()); ++lod) {
                    if (row < lods[lod]) {
                        --lods[lod];
                    }
                }
            }
        }
    };

    purgeEmptyRows();
    purgeEmptyColumns();
}

CoordinateSystemConverter::CoordinateSystemConverter(const CoordinateSystem& dstCoordinateSystem_,
                                                     RotationSequence dstRotationSequence_,
                                                     const RotationSign& dstRotationSigns_,
                                                     MemoryResource* memRes_) :
    dstCoordinateSystem{dstCoordinateSystem_},
    dstRotationSequence{dstRotationSequence_},
    dstRotationSigns{dstRotationSigns_},
    memRes{memRes_} {
}

void CoordinateSystemConverter::convertNeutralJointTranslations(DNA& dna,
                                                                const CoordinateSystem& srcCoordinateSystem,
                                                                RotationSequence srcRotationSequence,
                                                                const RotationSign& srcRotationSigns) {
    UNUSED(srcRotationSequence);
    UNUSED(srcRotationSigns);
    auto& xs = dna.definition.neutralJointTranslations.xs;
    auto& ys = dna.definition.neutralJointTranslations.ys;
    auto& zs = dna.definition.neutralJointTranslations.zs;
    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (std::size_t jointIndex = {}; jointIndex < xs.size(); ++jointIndex) {
        const tdm::fvec3 srcTranslation{xs[jointIndex], ys[jointIndex], zs[jointIndex]};
        const tdm::fvec3 dstTranslation = tdm::convert_position(srcTranslation, changeOfBasis);
        xs[jointIndex] = dstTranslation[0];
        ys[jointIndex] = dstTranslation[1];
        zs[jointIndex] = dstTranslation[2];
    }
}

void CoordinateSystemConverter::convertNeutralJointRotations(DNA& dna,
                                                             const CoordinateSystem& srcCoordinateSystem,
                                                             RotationSequence srcRotationSequence,
                                                             const RotationSign& srcRotationSigns) {
    const auto rotationUnit = static_cast<dna::RotationUnit>(dna.descriptor.rotationUnit);
    auto& xs = dna.definition.neutralJointRotations.xs;
    auto& ys = dna.definition.neutralJointRotations.ys;
    auto& zs = dna.definition.neutralJointRotations.zs;
    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (std::size_t jointIndex = {}; jointIndex < xs.size(); ++jointIndex) {
        const tdm::frad3 src = {fromAngles(xs[jointIndex], rotationUnit),
                                fromAngles(ys[jointIndex], rotationUnit),
                                fromAngles(zs[jointIndex], rotationUnit)};
        const tdm::frad3 dst = tdm::convert_rotation(src,
                                                     changeOfBasis,
                                                     srcRotationSequence,
                                                     srcRotationSigns,
                                                     dstRotationSequence,
                                                     dstRotationSigns);
        xs[jointIndex] = toAngles(dst[0], rotationUnit);
        ys[jointIndex] = toAngles(dst[1], rotationUnit);
        zs[jointIndex] = toAngles(dst[2], rotationUnit);
    }
}

void CoordinateSystemConverter::convertJointDeltas(DNA& dna,
                                                   const CoordinateSystem& srcCoordinateSystem,
                                                   RotationSequence srcRotationSequence,
                                                   const RotationSign& srcRotationSigns) {
    static constexpr auto jointAttrCount = 9ul;
    const auto jointGroupCount = static_cast<std::uint16_t>(dna.behavior.joints.jointGroups.size());
    const auto rotationUnit = static_cast<dna::RotationUnit>(dna.descriptor.rotationUnit);

    for (std::uint16_t jgIndex = {}; jgIndex < jointGroupCount; ++jgIndex) {
        const auto& originalInputIndices = dna.behavior.joints.jointGroups[jgIndex].inputIndices;
        const auto& originalOutputIndices = dna.behavior.joints.jointGroups[jgIndex].outputIndices;
        const auto& originalLODs = dna.behavior.joints.jointGroups[jgIndex].lods;
        const auto& originalValues = dna.behavior.joints.jointGroups[jgIndex].values;
        const auto colCount = originalInputIndices.size();
        const auto rowCount = originalOutputIndices.size();
        const auto jointCount = [&]() {
            UnorderedSet<std::uint16_t> jointIndices{memRes};
            for (std::size_t row = {}; row < rowCount; ++row) {
                jointIndices.insert(static_cast<std::uint16_t>(originalOutputIndices[row] / jointAttrCount));
            }
            return jointIndices.size();
        }();

        dna::DynArray<std::uint16_t> newLODs{originalLODs.size(), {}, memRes};
        dna::DynArray<std::uint16_t> newInputIndices{originalInputIndices.size(), {}, memRes};
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
        dna::DynArray<std::uint16_t> newOutputIndices{static_cast<std::size_t>(jointCount * jointAttrCount), {}, memRes};
        dna::AlignedDynArray<float> newValues{static_cast<std::size_t>(jointCount * jointAttrCount * colCount), {}, memRes};
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
        newInputIndices.assign(originalInputIndices.begin(), originalInputIndices.end());

        const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
        for (std::size_t col = {}; col < colCount; ++col) {
            std::size_t newRowIndex = {};
            for (std::size_t row = {}; row < rowCount && newRowIndex < newOutputIndices.size();) {
                tdm::fvec3 srcTranslation;
                tdm::frad3 srcRotation;
                tdm::fvec3 srcScale;
                const std::size_t jointIndex = originalOutputIndices[row] / jointAttrCount;
                while ((row < rowCount) && (jointIndex == (originalOutputIndices[row] / jointAttrCount))) {
                    const auto relAttrIndex = static_cast<std::uint16_t>(originalOutputIndices[row] % jointAttrCount);
                    const auto componentIndex = static_cast<std::uint16_t>(relAttrIndex % 3u);
                    if (relAttrIndex < 3) {
                        srcTranslation[componentIndex] = originalValues[row * colCount + col];
                    } else if (relAttrIndex < 6) {
                        srcRotation[componentIndex] = fromAngles(originalValues[row * colCount + col], rotationUnit);
                    } else {
                        srcScale[componentIndex] = originalValues[row * colCount + col];
                    }
                    ++row;
                }

                const tdm::fvec3 dstTranslation = tdm::convert_position(srcTranslation, changeOfBasis);
                const tdm::frad3 dstRotation = tdm::convert_rotation(srcRotation,
                                                                     changeOfBasis,
                                                                     srcRotationSequence,
                                                                     srcRotationSigns,
                                                                     dstRotationSequence,
                                                                     dstRotationSigns);
                const tdm::fvec3 dstScale = tdm::convert_scale(srcScale, changeOfBasis);

                newValues[(newRowIndex + 0) * colCount + col] = dstTranslation[0];
                newValues[(newRowIndex + 1) * colCount + col] = dstTranslation[1];
                newValues[(newRowIndex + 2) * colCount + col] = dstTranslation[2];

                newValues[(newRowIndex + 3) * colCount + col] = toAngles(dstRotation[0], rotationUnit);
                newValues[(newRowIndex + 4) * colCount + col] = toAngles(dstRotation[1], rotationUnit);
                newValues[(newRowIndex + 5) * colCount + col] = toAngles(dstRotation[2], rotationUnit);

                newValues[(newRowIndex + 6) * colCount + col] = dstScale[0];
                newValues[(newRowIndex + 7) * colCount + col] = dstScale[1];
                newValues[(newRowIndex + 8) * colCount + col] = dstScale[2];

                // TODO: This is wasteful to do for each column as it's the same
                for (std::uint16_t ri = {}; ri < jointAttrCount; ++ri) {
                    newOutputIndices[newRowIndex + ri] = static_cast<std::uint16_t>(jointIndex * jointAttrCount + ri);
                }

                newRowIndex += jointAttrCount;
            }
        }

        newLODs[0] = static_cast<std::uint16_t>(newOutputIndices.size());
        // This logic is dependent on the joint group containing output indices in joint order, i.e. no joints are split in half
        // within a joint group.
        for (std::uint16_t li = 1; li < newLODs.size(); ++li) {
            const std::uint16_t originalRowCount = originalLODs[li];
            if (originalRowCount > 0) {
                const auto jointIndex = originalOutputIndices[static_cast<std::uint16_t>(originalRowCount - 1)] / jointAttrCount;
                // Find position of last attribute
                const auto lastAttrPos = std::distance(newOutputIndices.begin(),
                                                       std::find(newOutputIndices.begin(),
                                                                 newOutputIndices.end(),
                                                                 jointIndex * jointAttrCount + (jointAttrCount - 1)));
                newLODs[li] = static_cast<std::uint16_t>(lastAttrPos + 1);
            }
        }

        defragmentJointGroup(newValues, newInputIndices, newOutputIndices, newLODs);
        dna.behavior.joints.jointGroups[jgIndex].values = std::move(newValues);
        dna.behavior.joints.jointGroups[jgIndex].inputIndices = std::move(newInputIndices);
        dna.behavior.joints.jointGroups[jgIndex].outputIndices = std::move(newOutputIndices);
        dna.behavior.joints.jointGroups[jgIndex].lods = std::move(newLODs);
    }
}

void CoordinateSystemConverter::convertVertexPositions(DNA& dna,
                                                       const CoordinateSystem& srcCoordinateSystem,
                                                       RotationSequence srcRotationSequence,
                                                       const RotationSign& srcRotationSigns) {
    UNUSED(srcRotationSequence);
    UNUSED(srcRotationSigns);
    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (std::size_t meshIndex = {}; meshIndex < dna.geometry.meshes.size(); ++meshIndex) {
        auto& vertices = dna.geometry.meshes[meshIndex].positions;
        for (std::size_t vertexIndex = {}; vertexIndex < vertices.xs.size(); ++vertexIndex) {
            const tdm::fvec3 srcPosition{vertices.xs[vertexIndex], vertices.ys[vertexIndex], vertices.zs[vertexIndex]};
            const tdm::fvec3 dstPosition = tdm::convert_position(srcPosition, changeOfBasis);
            vertices.xs[vertexIndex] = dstPosition[0];
            vertices.ys[vertexIndex] = dstPosition[1];
            vertices.zs[vertexIndex] = dstPosition[2];
        }
    }
}

void CoordinateSystemConverter::convertVertexNormals(DNA& dna,
                                                     const CoordinateSystem& srcCoordinateSystem,
                                                     RotationSequence srcRotationSequence,
                                                     const RotationSign& srcRotationSigns) {
    UNUSED(srcRotationSequence);
    UNUSED(srcRotationSigns);
    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (std::size_t meshIndex = {}; meshIndex < dna.geometry.meshes.size(); ++meshIndex) {
        auto& normals = dna.geometry.meshes[meshIndex].normals;
        for (std::size_t normalIndex = {}; normalIndex < normals.xs.size(); ++normalIndex) {
            const tdm::fvec3 srcNormal{normals.xs[normalIndex], normals.ys[normalIndex], normals.zs[normalIndex]};
            const tdm::fvec3 dstNormal = tdm::convert_direction(srcNormal, changeOfBasis, false);
            normals.xs[normalIndex] = dstNormal[0];
            normals.ys[normalIndex] = dstNormal[1];
            normals.zs[normalIndex] = dstNormal[2];
        }
    }
}

void CoordinateSystemConverter::convertBlendShapeDeltas(DNA& dna,
                                                        const CoordinateSystem& srcCoordinateSystem,
                                                        RotationSequence srcRotationSequence,
                                                        const RotationSign& srcRotationSigns) {
    UNUSED(srcRotationSequence);
    UNUSED(srcRotationSigns);
    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (std::size_t meshIndex = {}; meshIndex < dna.geometry.meshes.size(); ++meshIndex) {
        auto& mesh = dna.geometry.meshes[meshIndex];
        for (std::size_t bsTargetIndex = {}; bsTargetIndex < mesh.blendShapeTargets.size(); ++bsTargetIndex) {
            auto& deltas = mesh.blendShapeTargets[bsTargetIndex].deltas;
            for (std::size_t deltaIndex = {}; deltaIndex < deltas.xs.size(); ++deltaIndex) {
                const tdm::fvec3 srcDelta{deltas.xs[deltaIndex], deltas.ys[deltaIndex], deltas.zs[deltaIndex]};
                const tdm::fvec3 dstDelta = tdm::convert_position(srcDelta, changeOfBasis);
                deltas.xs[deltaIndex] = dstDelta[0];
                deltas.ys[deltaIndex] = dstDelta[1];
                deltas.zs[deltaIndex] = dstDelta[2];
            }
        }
    }
}

void CoordinateSystemConverter::convertRBFSolverRawControlValues(DNA& dna,
                                                                 const CoordinateSystem& srcCoordinateSystem,
                                                                 RotationSequence srcRotationSequence,
                                                                 const RotationSign& srcRotationSigns) {

    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (std::size_t solverIndex = {}; solverIndex < dna.rbfBehavior.solvers.size(); ++solverIndex) {
        auto& rawControlValues = dna.rbfBehavior.solvers[solverIndex].rawControlValues;
        if (rawControlValues.size() % 4ul == 0ul) {
            for (std::size_t offset = {}; offset < rawControlValues.size(); offset += 4ul) {
                const tdm::fquat srcPoseRotation{rawControlValues[offset + 0ul],
                                                 rawControlValues[offset + 1ul],
                                                 rawControlValues[offset + 2ul],
                                                 rawControlValues[offset + 3ul]};
                const tdm::frad3 srcPoseRotationEuler = srcPoseRotation.euler(srcRotationSequence, srcRotationSigns);
                const tdm::frad3 dstPoseRotationEuler = tdm::convert_rotation(srcPoseRotationEuler,
                                                                              changeOfBasis,
                                                                              srcRotationSequence,
                                                                              srcRotationSigns,
                                                                              dstRotationSequence,
                                                                              dstRotationSigns);
                const tdm::fquat dstPoseRotation{dstPoseRotationEuler, dstRotationSequence, dstRotationSigns};
                rawControlValues[offset + 0] = dstPoseRotation.x;
                rawControlValues[offset + 1] = dstPoseRotation.y;
                rawControlValues[offset + 2] = dstPoseRotation.z;
                rawControlValues[offset + 3] = dstPoseRotation.w;
            }
        }
    }
}

void CoordinateSystemConverter::convert(DNA& dna) {
    const auto srcX = dna.descriptor.coordinateSystem.xAxis;
    const auto srcY = dna.descriptor.coordinateSystem.yAxis;
    const auto srcZ = dna.descriptor.coordinateSystem.zAxis;
    const tdm::coord_sys& srcCoordinateSystem = {static_cast<tdm::axis_dir>(srcX),
                                                 static_cast<tdm::axis_dir>(srcY),
                                                 static_cast<tdm::axis_dir>(srcZ)};
    const tdm::rot_seq srcRotationSequence = dna.descriptorExt.rotationSequence;
    const tdm::rot_sign srcRotationSigns = dna.descriptorExt.rotationSign;

    convertNeutralJointTranslations(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);
    convertNeutralJointRotations(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);
    convertJointDeltas(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);
    convertVertexPositions(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);
    convertVertexNormals(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);
    convertBlendShapeDeltas(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);
    convertRBFSolverRawControlValues(dna, srcCoordinateSystem, srcRotationSequence, srcRotationSigns);

    dna.descriptor.coordinateSystem.xAxis = static_cast<std::uint16_t>(dstCoordinateSystem.x);
    dna.descriptor.coordinateSystem.yAxis = static_cast<std::uint16_t>(dstCoordinateSystem.y);
    dna.descriptor.coordinateSystem.zAxis = static_cast<std::uint16_t>(dstCoordinateSystem.z);
    dna.descriptorExt.rotationSequence = dstRotationSequence;
    dna.descriptorExt.rotationSign = dstRotationSigns;

    constexpr std::uint16_t minDNAGeneration = high16(static_cast<std::uint32_t>(FileVersion::v27));
    constexpr std::uint16_t minDNAVersion = low16(static_cast<std::uint32_t>(FileVersion::v27));
    if ((dna.version.generation == minDNAGeneration) && (dna.version.version < minDNAVersion)) {
        // File format must be upgraded to 2.7 at least, since the DescriptorExt layer is only serialized from version 2.7
        dna.version.version = minDNAVersion;
    }
}

}  // namespace dna
