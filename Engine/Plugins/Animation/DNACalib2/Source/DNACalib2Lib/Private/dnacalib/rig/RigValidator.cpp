// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/rig/RigValidator.h"

#include "dnacalib/TypeDefs.h"
#include "dnacalib/rig/Rig.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/utils/FormatString.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

static_assert(static_cast<int>(rdf::Direction::left) == static_cast<int>(dna::Direction::left) &&
                  static_cast<int>(rdf::Direction::right) == static_cast<int>(dna::Direction::right) &&
                  static_cast<int>(rdf::Direction::up) == static_cast<int>(dna::Direction::up) &&
                  static_cast<int>(rdf::Direction::down) == static_cast<int>(dna::Direction::down) &&
                  static_cast<int>(rdf::Direction::front) == static_cast<int>(dna::Direction::front) &&
                  static_cast<int>(rdf::Direction::back) == static_cast<int>(dna::Direction::back),
              "rdf::Direction enumerators must match dna::Direction");
static_assert(static_cast<int>(rdf::RotationSequence::xyz) == static_cast<int>(dna::RotationSequence::xyz) &&
                  static_cast<int>(rdf::RotationSequence::xzy) == static_cast<int>(dna::RotationSequence::xzy) &&
                  static_cast<int>(rdf::RotationSequence::yxz) == static_cast<int>(dna::RotationSequence::yxz) &&
                  static_cast<int>(rdf::RotationSequence::yzx) == static_cast<int>(dna::RotationSequence::yzx) &&
                  static_cast<int>(rdf::RotationSequence::zxy) == static_cast<int>(dna::RotationSequence::zxy) &&
                  static_cast<int>(rdf::RotationSequence::zyx) == static_cast<int>(dna::RotationSequence::zyx),
              "rdf::RotationSequence enumerators must match dna::RotationSequence");
static_assert(static_cast<int>(rdf::RotationDirection::negative) == static_cast<int>(dna::RotationDirection::negative) &&
                  static_cast<int>(rdf::RotationDirection::positive) == static_cast<int>(dna::RotationDirection::positive),
              "rdf::RotationDirection enumerator values must match dna::RotationDirection");
static_assert(static_cast<int>(rdf::FaceWindingOrder::ccw) == static_cast<int>(dna::FaceWindingOrder::ccw) &&
                  static_cast<int>(rdf::FaceWindingOrder::cw) == static_cast<int>(dna::FaceWindingOrder::cw),
              "rdf::FaceWindingOrder enumerators must match dna::FaceWindingOrder");
static_assert(static_cast<int>(rdf::TranslationUnit::cm) == static_cast<int>(dna::TranslationUnit::cm) &&
                  static_cast<int>(rdf::TranslationUnit::m) == static_cast<int>(dna::TranslationUnit::m),
              "rdf::TranslationUnit enumerators must match dna::TranslationUnit");
static_assert(static_cast<int>(rdf::RotationUnit::degrees) == static_cast<int>(dna::RotationUnit::degrees) &&
                  static_cast<int>(rdf::RotationUnit::radians) == static_cast<int>(dna::RotationUnit::radians),
              "rdf::RotationUnit enumerators must match dna::RotationUnit");

static const char* directionName(int value) {
    switch (value) {
    case static_cast<int>(rdf::Direction::left):
        return "left";
    case static_cast<int>(rdf::Direction::right):
        return "right";
    case static_cast<int>(rdf::Direction::up):
        return "up";
    case static_cast<int>(rdf::Direction::down):
        return "down";
    case static_cast<int>(rdf::Direction::front):
        return "front";
    case static_cast<int>(rdf::Direction::back):
        return "back";
    default:
        return "unknown";
    }
}

static const char* rotationSequenceName(int value) {
    switch (value) {
    case static_cast<int>(dna::RotationSequence::xyz):
        return "xyz";
    case static_cast<int>(dna::RotationSequence::xzy):
        return "xzy";
    case static_cast<int>(dna::RotationSequence::yxz):
        return "yxz";
    case static_cast<int>(dna::RotationSequence::yzx):
        return "yzx";
    case static_cast<int>(dna::RotationSequence::zxy):
        return "zxy";
    case static_cast<int>(dna::RotationSequence::zyx):
        return "zyx";
    default:
        return "unknown";
    }
}

static const char* rotationDirectionName(int value) {
    switch (value) {
    case static_cast<int>(dna::RotationDirection::negative):
        return "negative";
    case static_cast<int>(dna::RotationDirection::positive):
        return "positive";
    default:
        return "unknown";
    }
}

static const char* faceWindingOrderName(int value) {
    switch (value) {
    case static_cast<int>(dna::FaceWindingOrder::ccw):
        return "ccw";
    case static_cast<int>(dna::FaceWindingOrder::cw):
        return "cw";
    default:
        return "unknown";
    }
}

static const char* translationUnitName(int value) {
    switch (value) {
    case static_cast<int>(rdf::TranslationUnit::cm):
        return "cm";
    case static_cast<int>(rdf::TranslationUnit::m):
        return "m";
    default:
        return "unknown";
    }
}

static const char* rotationUnitName(int value) {
    switch (value) {
    case static_cast<int>(rdf::RotationUnit::degrees):
        return "degrees";
    case static_cast<int>(rdf::RotationUnit::radians):
        return "radians";
    default:
        return "unknown";
    }
}

tdm::coord_sys toTdm(const rdf::CoordinateSystem& coordinateSystem) {
    return {static_cast<tdm::axis_dir>(coordinateSystem.xAxis),
            static_cast<tdm::axis_dir>(coordinateSystem.yAxis),
            static_cast<tdm::axis_dir>(coordinateSystem.zAxis)};
}

bool RigValidator::checkDescriptorData(const RigDefinitionReader* rdfReader,
                                       const dna::Reader* dnaReader,
                                       MemoryResource* memRes) {
    status.reset();
    const auto rdfCoordSys = rdfReader->getCoordinateSystem();
    if (!toTdm(rdfCoordSys).valid<float>()) {
        const auto message = formatString(memRes,
                                          "The coordinate system in RDF (x=%s, y=%s, z=%s) is not valid.",
                                          directionName(static_cast<int>(rdfCoordSys.xAxis)),
                                          directionName(static_cast<int>(rdfCoordSys.yAxis)),
                                          directionName(static_cast<int>(rdfCoordSys.zAxis)));
        status.set(Rig::InvalidRDFCoordinateSystem, message.c_str());
        return false;
    }
    const auto dnaCoordSys = dnaReader->getCoordinateSystem();
    if (!dnaCoordSys.valid<float>()) {
        const auto message = formatString(memRes,
                                          "The coordinate system in DNA (x=%s, y=%s, z=%s) is not valid.",
                                          directionName(static_cast<int>(dnaCoordSys.x)),
                                          directionName(static_cast<int>(dnaCoordSys.y)),
                                          directionName(static_cast<int>(dnaCoordSys.z)));
        status.set(Rig::InvalidDNACoordinateSystem, message.c_str());
        return false;
    }
    if ((static_cast<int>(rdfCoordSys.xAxis) != static_cast<int>(dnaCoordSys.x)) ||
        (static_cast<int>(rdfCoordSys.yAxis) != static_cast<int>(dnaCoordSys.y)) ||
        (static_cast<int>(rdfCoordSys.zAxis) != static_cast<int>(dnaCoordSys.z))) {
        const auto message = formatString(memRes,
                                          "The coordinate system in RDF (x=%s, y=%s, z=%s) does not match the coordinate "
                                          "system in DNA (x=%s, y=%s, z=%s). Both must be loaded into the same coordinate "
                                          "system (e.g. through their reader configurations).",
                                          directionName(static_cast<int>(rdfCoordSys.xAxis)),
                                          directionName(static_cast<int>(rdfCoordSys.yAxis)),
                                          directionName(static_cast<int>(rdfCoordSys.zAxis)),
                                          directionName(static_cast<int>(dnaCoordSys.x)),
                                          directionName(static_cast<int>(dnaCoordSys.y)),
                                          directionName(static_cast<int>(dnaCoordSys.z)));
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    if (static_cast<int>(rdfReader->getRotationSequence()) != static_cast<int>(dnaReader->getRotationSequence())) {
        const auto message = formatString(memRes,
                                          "The rotation sequence in RDF (%s) does not match the rotation sequence in DNA (%s).",
                                          rotationSequenceName(static_cast<int>(rdfReader->getRotationSequence())),
                                          rotationSequenceName(static_cast<int>(dnaReader->getRotationSequence())));
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    const auto rdfRotationSign = rdfReader->getRotationSign();
    const auto dnaRotationSign = dnaReader->getRotationSign();
    if ((static_cast<int>(rdfRotationSign.x) != static_cast<int>(dnaRotationSign.x)) ||
        (static_cast<int>(rdfRotationSign.y) != static_cast<int>(dnaRotationSign.y)) ||
        (static_cast<int>(rdfRotationSign.z) != static_cast<int>(dnaRotationSign.z))) {
        const auto message = formatString(memRes,
                                          "The rotation sign in RDF (x=%s, y=%s, z=%s) does not match the rotation sign in "
                                          "DNA (x=%s, y=%s, z=%s).",
                                          rotationDirectionName(static_cast<int>(rdfRotationSign.x)),
                                          rotationDirectionName(static_cast<int>(rdfRotationSign.y)),
                                          rotationDirectionName(static_cast<int>(rdfRotationSign.z)),
                                          rotationDirectionName(static_cast<int>(dnaRotationSign.x)),
                                          rotationDirectionName(static_cast<int>(dnaRotationSign.y)),
                                          rotationDirectionName(static_cast<int>(dnaRotationSign.z)));
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    if (static_cast<int>(rdfReader->getFaceWindingOrder()) != static_cast<int>(dnaReader->getFaceWindingOrder())) {
        const auto message = formatString(memRes,
                                          "The face winding order in RDF (%s) does not match the face winding order in DNA (%s).",
                                          faceWindingOrderName(static_cast<int>(rdfReader->getFaceWindingOrder())),
                                          faceWindingOrderName(static_cast<int>(dnaReader->getFaceWindingOrder())));
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    if (static_cast<int>(rdfReader->getTranslationUnit()) != static_cast<int>(dnaReader->getTranslationUnit())) {
        const auto message = formatString(memRes,
                                          "The translation unit in RDF (%s) does not match the translation unit in DNA (%s).",
                                          translationUnitName(static_cast<int>(rdfReader->getTranslationUnit())),
                                          translationUnitName(static_cast<int>(dnaReader->getTranslationUnit())));
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }
    if (static_cast<int>(rdfReader->getRotationUnit()) != static_cast<int>(dnaReader->getRotationUnit())) {
        const auto message = formatString(memRes,
                                          "The rotation unit in RDF (%s) does not match the rotation unit in DNA (%s).",
                                          rotationUnitName(static_cast<int>(rdfReader->getRotationUnit())),
                                          rotationUnitName(static_cast<int>(dnaReader->getRotationUnit())));
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }
    return true;
}

bool RigValidator::checkControlData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes) {
    status.reset();
    const auto rdfGUICtrlCount = rdfReader->getGUIControlCount();
    const auto dnaGUICtrlCount = dnaReader->getGUIControlCount();
    if (rdfGUICtrlCount != dnaGUICtrlCount) {
        const auto message =
            formatString(memRes,
                         "The number of GUI controls in RDF (%u) does not match the number of GUI controls in DNA (%u).",
                         rdfGUICtrlCount,
                         dnaGUICtrlCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }
    for (std::uint16_t ctrlIndex = {}; ctrlIndex < rdfGUICtrlCount; ++ctrlIndex) {
        if (rdfReader->getGUIControlName(ctrlIndex) != dnaReader->getGUIControlName(ctrlIndex)) {
            const auto message =
                formatString(memRes,
                             "The GUI control name in RDF (%u) '%s', does not match the GUI control name in DNA (%u) '%s'.",
                             ctrlIndex,
                             rdfReader->getGUIControlName(ctrlIndex).c_str(),
                             ctrlIndex,
                             dnaReader->getGUIControlName(ctrlIndex).c_str());
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
    }

    const auto getRDFRawControlsExportedToRig = [&rdfReader, &memRes]() {
        Vector<std::uint16_t> rawControlsExportedToRig{memRes};
        rawControlsExportedToRig.reserve(rdfReader->getControlCount());
        for (std::uint16_t i = 0; i < rdfReader->getControlCount(); ++i) {
            if (rdfReader->getControlExportedToRig(i) && (rdfReader->getControlType(i) == rdf::ControlType::Raw)) {
                rawControlsExportedToRig.push_back(i);
            }
        }
        rawControlsExportedToRig.shrink_to_fit();
        return rawControlsExportedToRig;
    };
    const auto rdfRawCtrlCount = getRDFRawControlsExportedToRig().size();
    const auto dnaRawCtrlCount = dnaReader->getRawControlCount();
    if (rdfRawCtrlCount != dnaRawCtrlCount) {
        const auto message =
            formatString(memRes,
                         "The number of raw controls in RDF (%u) does not match the number of raw controls in DNA (%u).",
                         rdfRawCtrlCount,
                         dnaRawCtrlCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    for (std::uint16_t ctrlIndex = {}; ctrlIndex < rdfRawCtrlCount; ++ctrlIndex) {
        if (rdfReader->getControlName(ctrlIndex) != dnaReader->getRawControlName(ctrlIndex)) {
            const auto message =
                formatString(memRes,
                             "The raw control name in RDF (%u) '%s', does not match the raw control name in DNA (%u) '%s'.",
                             ctrlIndex,
                             rdfReader->getControlName(ctrlIndex).c_str(),
                             ctrlIndex,
                             dnaReader->getRawControlName(ctrlIndex).c_str());
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
    }

    const auto rdfPSDCtrlCount = rdfReader->getPSDNetCount();
    const auto dnaPSDCtrlCount = dnaReader->getPSDCount();
    if (rdfPSDCtrlCount != dnaPSDCtrlCount) {
        const auto message =
            formatString(memRes,
                         "The number of PSD controls in RDF (%u) does not match the number of PSD controls in DNA (%u).",
                         rdfPSDCtrlCount,
                         dnaPSDCtrlCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }
    return true;
}

bool RigValidator::checkJointData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes) {
    status.reset();
    const auto rdfJointCount = rdfReader->getJointCount();
    const auto dnaJointCount = dnaReader->getJointCount();
    if (rdfJointCount != dnaJointCount) {
        const auto message = formatString(memRes,
                                          "The number of joints in RDF (%u) does not match the number of joints in DNA (%u).",
                                          rdfJointCount,
                                          dnaJointCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    const auto rdfJointHierarchy = rdfReader->getJointHierarchy();
    assert(rdfJointCount == rdfJointHierarchy.size());
    for (std::uint16_t jointIndex = {}; jointIndex < rdfJointCount; ++jointIndex) {
        const auto dnaParentIndex = dnaReader->getJointParentIndex(jointIndex);
        if (dnaParentIndex != rdfJointHierarchy[jointIndex]) {
            status.set(Rig::IncompatibleRDFAndDNAError, "The joint hierarchy in RDF does not match the joint hierarchy in DNA.");
            return false;
        }
    }

    for (std::uint16_t jointIndex = {}; jointIndex < rdfJointCount; ++jointIndex) {
        if (rdfReader->getJointName(jointIndex) != dnaReader->getJointName(jointIndex)) {
            const auto message = formatString(memRes,
                                              "The joint name in RDF (%u) '%s', does not match the joint name in DNA (%u) '%s'.",
                                              jointIndex,
                                              rdfReader->getJointName(jointIndex).c_str(),
                                              jointIndex,
                                              dnaReader->getJointName(jointIndex).c_str());
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
    }
    return true;
}

bool RigValidator::checkMeshData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes) {
    status.reset();
    const auto getRDFMeshExportedToRig = [&rdfReader, &memRes]() {
        Vector<std::uint16_t> meshesExportedToRig{memRes};
        meshesExportedToRig.reserve(rdfReader->getMeshCount());
        for (std::uint16_t i = 0; i < rdfReader->getMeshCount(); ++i) {
            if (rdfReader->getMeshExportedToRig(i)) {
                meshesExportedToRig.push_back(i);
            }
        }
        meshesExportedToRig.shrink_to_fit();
        return meshesExportedToRig;
    };

    const auto rdfMeshCount = getRDFMeshExportedToRig().size();
    const auto dnaMeshCount = dnaReader->getMeshCount();
    if (rdfMeshCount != dnaMeshCount) {
        const auto message = formatString(memRes,
                                          "The number of meshes in RDF (%u) does not match the number of meshes in DNA (%u).",
                                          rdfMeshCount,
                                          dnaMeshCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    bool rdfIsJointsOnly = true;
    for (std::uint16_t i = 0; i < rdfReader->getExpressionCount(); ++i) {
        if (isDeformationType(i, rdfReader, DeformationType::BlendShapesOnly) ||
            isDeformationType(i, rdfReader, DeformationType::JointsAndBlendShapes)) {
            rdfIsJointsOnly = false;
            break;
        }
    }
    bool dnaIsJointsOnly = true;
    for (std::uint16_t i = 0; i < dnaReader->getMeshCount(); ++i) {
        if (dnaReader->getBlendShapeTargetCount(i) > 0) {
            dnaIsJointsOnly = false;
            break;
        }
    }
    if (rdfIsJointsOnly != dnaIsJointsOnly) {
        const auto message = formatString(memRes,
                                          "RDF %s, while DNA %s.",
                                          rdfIsJointsOnly ? "is joints only" : "has blendshapes",
                                          dnaIsJointsOnly ? "is joints only" : "has blendshapes",
                                          dnaMeshCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    for (std::uint16_t meshIndex = 0; meshIndex < rdfMeshCount; ++meshIndex) {
        if (rdfReader->getMeshVertexCount(meshIndex) != dnaReader->getVertexPositionCount(meshIndex)) {
            const auto message = formatString(
                memRes,
                "The vertex count for mesh `%s` (%u) in RDF (%u) does not match the vertex count for mesh `%s` (%u) in DNA (%u).",
                rdfReader->getMeshName(meshIndex).c_str(),
                meshIndex,
                rdfReader->getMeshVertexCount(meshIndex),
                dnaReader->getMeshName(meshIndex).c_str(),
                meshIndex,
                dnaReader->getVertexPositionCount(meshIndex));
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
        if (rdfReader->getMeshUVCount(meshIndex) != dnaReader->getVertexTextureCoordinateCount(meshIndex)) {
            const auto message = formatString(memRes,
                                              "The UV count for mesh `%s` (%u) in RDF (%u) does not match the vertex texture "
                                              "coordinate count for mesh `%s` (%u) in DNA (%u).",
                                              rdfReader->getMeshName(meshIndex).c_str(),
                                              meshIndex,
                                              rdfReader->getMeshUVCount(meshIndex),
                                              dnaReader->getMeshName(meshIndex).c_str(),
                                              meshIndex,
                                              dnaReader->getVertexTextureCoordinateCount(meshIndex));
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
        if (rdfReader->getMeshFaceCount(meshIndex) != dnaReader->getFaceCount(meshIndex)) {
            const auto message = formatString(
                memRes,
                "The face count for mesh `%s` (%u) in RDF (%u) does not match the face count for mesh `%s` (%u) in DNA (%u).",
                rdfReader->getMeshName(meshIndex).c_str(),
                meshIndex,
                rdfReader->getMeshFaceCount(meshIndex),
                dnaReader->getMeshName(meshIndex).c_str(),
                meshIndex,
                dnaReader->getFaceCount(meshIndex));
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }

        for (std::uint32_t faceIndex = 0; faceIndex < rdfReader->getMeshFaceCount(meshIndex); ++faceIndex) {
            const auto rdfFaceVertexIndices = rdfReader->getMeshFaceVertexIndices(meshIndex, faceIndex);
            const auto dnaFaceVertexLayoutIndices = dnaReader->getFaceVertexLayoutIndices(meshIndex, faceIndex);
            const auto dnaVertexPositionIndices = dnaReader->getVertexLayoutPositionIndices(meshIndex);
            if (rdfFaceVertexIndices.size() != dnaFaceVertexLayoutIndices.size()) {
                const auto message = formatString(memRes,
                                                  "The face vertex indices count for mesh `%s` (%u), face (%u) in RDF (%zu) does "
                                                  "not match the face indices count for mesh `%s` (%u), face (%u) in DNA (%zu).",
                                                  rdfReader->getMeshName(meshIndex).c_str(),
                                                  meshIndex,
                                                  faceIndex,
                                                  rdfFaceVertexIndices.size(),
                                                  dnaReader->getMeshName(meshIndex).c_str(),
                                                  meshIndex,
                                                  faceIndex,
                                                  dnaFaceVertexLayoutIndices.size());
                status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                return false;
            }

            for (std::size_t fvi = 0; fvi < rdfFaceVertexIndices.size(); ++fvi) {
                const auto layoutIndex = dnaFaceVertexLayoutIndices[fvi];
                if (layoutIndex >= dnaVertexPositionIndices.size()) {
                    const auto message =
                        formatString(memRes,
                                     "The face vertex layout index (%u) for mesh `%s` (%u), face (%u) in DNA is out of bounds "
                                     "(layout count: %zu).",
                                     layoutIndex,
                                     dnaReader->getMeshName(meshIndex).c_str(),
                                     meshIndex,
                                     faceIndex,
                                     dnaVertexPositionIndices.size());
                    status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                    return false;
                }
                const auto dnaFaceVertexIndex = dnaVertexPositionIndices[layoutIndex];
                if (rdfFaceVertexIndices[fvi] != dnaFaceVertexIndex) {
                    const auto message = formatString(memRes,
                                                      "The face vertex index for mesh `%s` (%u), face (%u) in RDF (%u) does not "
                                                      "match the face vertex index for mesh `%s` (%u), face (%u) in DNA (%u).",
                                                      rdfReader->getMeshName(meshIndex).c_str(),
                                                      meshIndex,
                                                      faceIndex,
                                                      rdfFaceVertexIndices[fvi],
                                                      dnaReader->getMeshName(meshIndex).c_str(),
                                                      meshIndex,
                                                      faceIndex,
                                                      dnaFaceVertexIndex);
                    status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                    return false;
                }
            }
        }

        if (rdfReader->getMeshMaximumInfluencePerVertex(meshIndex) != dnaReader->getMaximumInfluencePerVertex(meshIndex)) {
            const auto message = formatString(memRes,
                                              "The maximum influence per vertex for mesh `%s` (%u) in RDF (%u) does not match "
                                              "the maximum influence per vertex for mesh `%s` (%u) in DNA (%u).",
                                              rdfReader->getMeshName(meshIndex).c_str(),
                                              meshIndex,
                                              rdfReader->getMeshMaximumInfluencePerVertex(meshIndex),
                                              dnaReader->getMeshName(meshIndex).c_str(),
                                              meshIndex,
                                              dnaReader->getMaximumInfluencePerVertex(meshIndex));
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }

        const auto getMeshBlendShapeChannels = [&dnaReader, &memRes](std::uint16_t meshIdx) {
            Vector<std::uint16_t> blendShapeChannels{memRes};
            blendShapeChannels.reserve(dnaReader->getBlendShapeTargetCount(meshIdx));
            for (std::uint16_t mappingIndex = 0; mappingIndex < dnaReader->getMeshBlendShapeChannelMappingCount();
                 ++mappingIndex) {
                const auto mapping = dnaReader->getMeshBlendShapeChannelMapping(mappingIndex);
                if (mapping.meshIndex == meshIdx) {
                    blendShapeChannels.push_back(mapping.blendShapeChannelIndex);
                }
            }
            blendShapeChannels.shrink_to_fit();
            return blendShapeChannels;
        };

        const auto dnaMeshBlendShapeChannels = getMeshBlendShapeChannels(meshIndex);
        if (rdfReader->getMeshBlendShapeChannelCount(meshIndex) != dnaMeshBlendShapeChannels.size()) {
            const auto message = formatString(memRes,
                                              "The blend shape channel count for mesh `%s` (%u) in RDF (%u) does not match the "
                                              "blend shape channel count for mesh `%s` (%u) in DNA (%u).",
                                              rdfReader->getMeshName(meshIndex).c_str(),
                                              meshIndex,
                                              rdfReader->getMeshBlendShapeChannelCount(meshIndex),
                                              dnaReader->getMeshName(meshIndex).c_str(),
                                              meshIndex,
                                              dnaMeshBlendShapeChannels.size());
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
    }

    return true;
}

bool RigValidator::checkLODData(const RigDefinitionReader* rdfReader, const dna::Reader* dnaReader, MemoryResource* memRes) {
    status.reset();
    const auto rdfLODCount = rdfReader->getLODCount();
    const auto dnaLODCount = dnaReader->getLODCount();
    if (rdfLODCount != dnaLODCount) {
        const auto message = formatString(memRes,
                                          "The number of LODs in RDF (%u) does not match the number of LODs in DNA (%u).",
                                          rdfLODCount,
                                          dnaLODCount);
        status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
        return false;
    }

    const auto getRDFMeshesExportedToRigForLOD = [&rdfReader, &memRes](std::uint16_t lod) {
        const auto& meshesInLOD = rdfReader->getLODMeshIndices(lod);
        Vector<std::uint16_t> meshesExportedToRig{memRes};
        meshesExportedToRig.reserve(meshesInLOD.size());
        for (const auto i : meshesInLOD) {
            if (rdfReader->getMeshExportedToRig(i)) {
                meshesExportedToRig.push_back(i);
            }
        }
        meshesExportedToRig.shrink_to_fit();
        return meshesExportedToRig;
    };

    // Each LOD in DNA contains joints specific to it, as well as all joints present in LODs lower than itself. Here we make sure
    // that RDF does too, so we could compare the two.
    Vector<UnorderedSet<std::uint16_t>> rdfJointsPerLODIncludingLowerLODs{memRes};
    rdfJointsPerLODIncludingLowerLODs.resize(rdfLODCount);
    for (std::uint16_t i = rdfLODCount; i > 0u; --i) {
        const auto currentLODIndex = static_cast<std::uint16_t>(i - 1u);
        const auto rdfCurrentLODJointIndices = rdfReader->getLODJointIndices(currentLODIndex);
        rdfJointsPerLODIncludingLowerLODs[currentLODIndex].insert(rdfCurrentLODJointIndices.begin(),
                                                                  rdfCurrentLODJointIndices.end());
        if (currentLODIndex != rdfLODCount - 1u) {
            assert(i < rdfJointsPerLODIncludingLowerLODs.size());
            rdfJointsPerLODIncludingLowerLODs[currentLODIndex].insert(rdfJointsPerLODIncludingLowerLODs[i].begin(),
                                                                      rdfJointsPerLODIncludingLowerLODs[i].end());
        }
    }

    for (std::uint16_t lod = {}; lod < rdfLODCount; ++lod) {
        const auto rdfMeshPerLOD = getRDFMeshesExportedToRigForLOD(lod);
        const auto dnaMeshPerLOD = dnaReader->getMeshIndicesForLOD(lod);
        if (rdfMeshPerLOD.size() != dnaMeshPerLOD.size()) {
            const auto message = formatString(
                memRes,
                "The number of mesh indices in RDF (%u) does not match the number of mesh indices in DNA (%u) on LOD (%u).",
                rdfMeshPerLOD.size(),
                dnaMeshPerLOD.size(),
                lod);
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
        for (std::uint16_t i = 0; i < rdfMeshPerLOD.size(); ++i) {
            if (rdfReader->getMeshName(rdfMeshPerLOD[i]) != dnaReader->getMeshName(dnaMeshPerLOD[i])) {
                const auto message =
                    formatString(memRes,
                                 "The mesh name in RDF (%u) '%s', does not match the mesh name in DNA (%u) '%s', on LOD (%u).",
                                 rdfMeshPerLOD[i],
                                 rdfReader->getMeshName(rdfMeshPerLOD[i]).c_str(),
                                 dnaMeshPerLOD[i],
                                 dnaReader->getMeshName(dnaMeshPerLOD[i]).c_str(),
                                 lod);
                status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                return false;
            }
        }
        const auto dnaBlendShapeChannelsPerLOD = dnaReader->getBlendShapeChannelIndicesForLOD(lod);
        const auto rdfBlendShapeChannelsPerLOD = rdfReader->getLODBlendShapeChannelIndices(lod);
        if (dnaBlendShapeChannelsPerLOD.size() != rdfBlendShapeChannelsPerLOD.size()) {
            const auto message = formatString(memRes,
                                              "The number of blend shape channel indices in RDF (%u) does not match the number "
                                              "of blend shape channel indices in DNA (%u) on LOD (%u).",
                                              rdfBlendShapeChannelsPerLOD.size(),
                                              dnaBlendShapeChannelsPerLOD.size(),
                                              lod);
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
        for (std::uint16_t i = 0; i < rdfBlendShapeChannelsPerLOD.size(); ++i) {
            if (dnaBlendShapeChannelsPerLOD[i] != rdfBlendShapeChannelsPerLOD[i]) {
                const auto message = formatString(memRes,
                                                  "Blend shape channel index in RDF (%u), does not match the blend shape channel "
                                                  "index in DNA (%u), on LOD (%u).",
                                                  rdfBlendShapeChannelsPerLOD[i],
                                                  dnaBlendShapeChannelsPerLOD[i],
                                                  lod);
                status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                return false;
            }
        }

        const auto dnaJointsPerLOD = dnaReader->getJointIndicesForLOD(lod);
        const auto rdfJointsPerLOD = rdfJointsPerLODIncludingLowerLODs[lod];
        Vector<std::uint16_t> sortedDNAJointsPerLOD{memRes};
        Vector<std::uint16_t> sortedRDFJointsPerLOD{memRes};
        sortedDNAJointsPerLOD.assign(dnaJointsPerLOD.begin(), dnaJointsPerLOD.end());
        sortedRDFJointsPerLOD.assign(rdfJointsPerLOD.begin(), rdfJointsPerLOD.end());
        std::sort(sortedDNAJointsPerLOD.begin(), sortedDNAJointsPerLOD.end());
        std::sort(sortedRDFJointsPerLOD.begin(), sortedRDFJointsPerLOD.end());

        if (sortedDNAJointsPerLOD.size() != sortedRDFJointsPerLOD.size()) {
            const auto message = formatString(
                memRes,
                "The number of joint indices in RDF (%u) does not match the number of joint indices in DNA (%u) on LOD (%u).",
                sortedRDFJointsPerLOD.size(),
                sortedDNAJointsPerLOD.size(),
                lod);
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }

        for (std::uint16_t i = 0; i < sortedRDFJointsPerLOD.size(); ++i) {
            if (sortedDNAJointsPerLOD[i] != sortedRDFJointsPerLOD[i]) {
                const auto message =
                    formatString(memRes,
                                 "Joint index in RDF (%u), does not match the joint index in DNA (%u), on LOD (%u).",
                                 sortedRDFJointsPerLOD[i],
                                 sortedDNAJointsPerLOD[i],
                                 lod);
                status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                return false;
            }
        }

        // The order of animated maps differs between DNA and RDF, so we just check that they contain same indices.
        const auto dnaAnimatedMapIndicesPerLOD = dnaReader->getAnimatedMapIndicesForLOD(lod);
        const auto rdfAnimatedMapIndicesPerLOD = rdfReader->getLODAnimatedMapChannelIndices(lod);
        Vector<std::uint16_t> sortedDNAAnimatedMapsPerLOD{memRes};
        Vector<std::uint16_t> sortedRDFAnimatedMapsPerLOD{memRes};
        sortedDNAAnimatedMapsPerLOD.assign(dnaAnimatedMapIndicesPerLOD.begin(), dnaAnimatedMapIndicesPerLOD.end());
        sortedRDFAnimatedMapsPerLOD.assign(rdfAnimatedMapIndicesPerLOD.begin(), rdfAnimatedMapIndicesPerLOD.end());
        std::sort(sortedDNAAnimatedMapsPerLOD.begin(), sortedDNAAnimatedMapsPerLOD.end());
        std::sort(sortedRDFAnimatedMapsPerLOD.begin(), sortedRDFAnimatedMapsPerLOD.end());

        if (sortedDNAAnimatedMapsPerLOD.size() != sortedRDFAnimatedMapsPerLOD.size()) {
            const auto message = formatString(memRes,
                                              "The number of animated map channel indices in RDF (%u) does not match the number "
                                              "of animated map indices in DNA (%u) on LOD (%u).",
                                              sortedRDFAnimatedMapsPerLOD.size(),
                                              sortedDNAAnimatedMapsPerLOD.size(),
                                              lod);
            status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
            return false;
        }
        for (std::uint16_t i = 0; i < sortedRDFAnimatedMapsPerLOD.size(); ++i) {
            if (sortedDNAAnimatedMapsPerLOD[i] != sortedRDFAnimatedMapsPerLOD[i]) {
                const auto message = formatString(
                    memRes,
                    "Animated map channel index in RDF (%u), does not match the animated map index in DNA (%u), on LOD (%u).",
                    sortedRDFAnimatedMapsPerLOD[i],
                    sortedDNAAnimatedMapsPerLOD[i],
                    lod);
                status.set(Rig::IncompatibleRDFAndDNAError, message.c_str());
                return false;
            }
        }
    }
    return true;
}

bool RigValidator::validateCompatibility(const RigDefinitionReader* rdfReader,
                                         const dna::Reader* dnaReader,
                                         MemoryResource* memRes) {
    status.reset();
    if (rdfReader == nullptr) {
        const auto message = formatString(memRes, "%s", "Rig definition reader passed to Rig is null.");
        status.set(Rig::RigDefinitionReaderIsNull, message.c_str());
        return false;
    }
    rdfReader->validate();
    if (!dnac2::Status::isOk()) {
        return false;
    }
    if (dnaReader == nullptr) {
        const auto message = formatString(memRes, "%s", "DNA reader passed to Rig is null.");
        status.set(Rig::DNAReaderIsNull, message.c_str());
        return false;
    }

    if (!checkDescriptorData(rdfReader, dnaReader, memRes)) {
        return false;
    }
    if (!checkControlData(rdfReader, dnaReader, memRes)) {
        return false;
    }
    if (!checkJointData(rdfReader, dnaReader, memRes)) {
        return false;
    }
    if (!checkMeshData(rdfReader, dnaReader, memRes)) {
        return false;
    }
    if (!checkLODData(rdfReader, dnaReader, memRes)) {
        return false;
    }
    return true;
}

}  // namespace dnac2
