// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdf/CoordinateSystemConverter.h"

#include "rdf/RigDefinition.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <tdm/TDM.h>

#include <algorithm>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

// The rdf-local enums are serialized into files and exposed through the public API without
// dragging in TDM, but the converter relies on them being value-compatible with their TDM
// counterparts. These guards catch any upstream reordering.
static_assert(static_cast<int>(Direction::left) == static_cast<int>(tdm::axis_dir::left) &&
                  static_cast<int>(Direction::right) == static_cast<int>(tdm::axis_dir::right) &&
                  static_cast<int>(Direction::up) == static_cast<int>(tdm::axis_dir::up) &&
                  static_cast<int>(Direction::down) == static_cast<int>(tdm::axis_dir::down) &&
                  static_cast<int>(Direction::front) == static_cast<int>(tdm::axis_dir::front) &&
                  static_cast<int>(Direction::back) == static_cast<int>(tdm::axis_dir::back),
              "rdf::Direction enumerator values must match tdm::axis_dir");
static_assert(static_cast<int>(RotationSequence::xyz) == static_cast<int>(tdm::rot_seq::xyz) &&
                  static_cast<int>(RotationSequence::xzy) == static_cast<int>(tdm::rot_seq::xzy) &&
                  static_cast<int>(RotationSequence::yxz) == static_cast<int>(tdm::rot_seq::yxz) &&
                  static_cast<int>(RotationSequence::yzx) == static_cast<int>(tdm::rot_seq::yzx) &&
                  static_cast<int>(RotationSequence::zxy) == static_cast<int>(tdm::rot_seq::zxy) &&
                  static_cast<int>(RotationSequence::zyx) == static_cast<int>(tdm::rot_seq::zyx),
              "rdf::RotationSequence enumerator values must match tdm::rot_seq");
static_assert(static_cast<int>(RotationDirection::negative) == static_cast<int>(tdm::rot_dir::negative) &&
                  static_cast<int>(RotationDirection::positive) == static_cast<int>(tdm::rot_dir::positive),
              "rdf::RotationDirection enumerator values must match tdm::rot_dir");

namespace {

tdm::coord_sys toTdm(const CoordinateSystem& coordinateSystem) {
    return {static_cast<tdm::axis_dir>(coordinateSystem.xAxis),
            static_cast<tdm::axis_dir>(coordinateSystem.yAxis),
            static_cast<tdm::axis_dir>(coordinateSystem.zAxis)};
}

tdm::rot_seq toTdm(RotationSequence rotationSequence) {
    return static_cast<tdm::rot_seq>(rotationSequence);
}

tdm::rot_sign toTdm(const RotationSign& rotationSign) {
    return {static_cast<tdm::rot_dir>(rotationSign.x),
            static_cast<tdm::rot_dir>(rotationSign.y),
            static_cast<tdm::rot_dir>(rotationSign.z)};
}

tdm::frad fromAngles(float angle, RotationUnit rotationUnit) {
    return (rotationUnit == RotationUnit::degrees) ? tdm::frad{tdm::fdeg{angle}} : tdm::frad{angle};
}

float toAngles(tdm::frad angle, RotationUnit rotationUnit) {
    return (rotationUnit == RotationUnit::degrees) ? tdm::fdeg{angle}.value : angle.value;
}

void convertSplitJointsRotations(RigDefinition& rigDefinition,
                                 const tdm::coord_sys& srcCoordinateSystem,
                                 tdm::rot_seq srcRotationSequence,
                                 const tdm::rot_sign& srcRotationSigns,
                                 const tdm::coord_sys& dstCoordinateSystem,
                                 tdm::rot_seq dstRotationSequence,
                                 const tdm::rot_sign& dstRotationSigns) {
    const RotationUnit rotationUnit = rigDefinition.descriptor.rotationUnit;
    const tdm::fmat3 changeOfBasis = tdm::change_of_basis<float>(srcCoordinateSystem, dstCoordinateSystem);
    for (auto& splitJoints : rigDefinition.splitJoints) {
        const tdm::frad3 src = {fromAngles(splitJoints.rotationX, rotationUnit),
                                fromAngles(splitJoints.rotationY, rotationUnit),
                                fromAngles(splitJoints.rotationZ, rotationUnit)};
        const tdm::frad3 dst = tdm::convert_rotation(src,
                                                     changeOfBasis,
                                                     srcRotationSequence,
                                                     srcRotationSigns,
                                                     dstRotationSequence,
                                                     dstRotationSigns);
        splitJoints.rotationX = toAngles(dst[0], rotationUnit);
        splitJoints.rotationY = toAngles(dst[1], rotationUnit);
        splitJoints.rotationZ = toAngles(dst[2], rotationUnit);
    }
}

void convertFaceWinding(RigDefinition& rigDefinition,
                        const tdm::coord_sys& srcCoordinateSystem,
                        FaceWindingOrder srcFaceWindingOrder,
                        const tdm::coord_sys& dstCoordinateSystem,
                        FaceWindingOrder dstFaceWindingOrder) {
    // The source winding convention describes face vertex order as CCW/CW viewed from the
    // outward normal in src space. An orientation-reversing change of basis (different
    // handedness between src and dst) flips the operational meaning of "outward normal"
    // relative to face vertex order, while pure axis permutations that keep handedness
    // preserve it. Compute what the source winding "looks like" in dst space and flip the
    // face vertex order if it doesn't match the requested winding.
    const auto invertWinding = [](FaceWindingOrder fwo) {
        return (fwo == FaceWindingOrder::ccw) ? FaceWindingOrder::cw : FaceWindingOrder::ccw;
    };
    const bool basisPreservesOrientation = (srcCoordinateSystem.handedness<float>() == dstCoordinateSystem.handedness<float>());
    const FaceWindingOrder srcWindingInDst = basisPreservesOrientation ? srcFaceWindingOrder : invertWinding(srcFaceWindingOrder);
    if (srcWindingInDst != dstFaceWindingOrder) {
        for (auto& mesh : rigDefinition.meshes) {
            for (auto& face : mesh.faces) {
                std::reverse(face.vertexIndices.begin(), face.vertexIndices.end());
            }
        }
    }
}

}  // namespace

CoordinateSystemConverter::CoordinateSystemConverter(const CoordinateSystem& dstCoordinateSystem_,
                                                     RotationSequence dstRotationSequence_,
                                                     const RotationSign& dstRotationSigns_,
                                                     FaceWindingOrder dstFaceWindingOrder_,
                                                     MemoryResource* /*unused*/) :
    dstCoordinateSystem{dstCoordinateSystem_},
    dstRotationSequence{dstRotationSequence_},
    dstRotationSigns{dstRotationSigns_},
    dstFaceWindingOrder{dstFaceWindingOrder_} {
}

void CoordinateSystemConverter::convert(RigDefinition& rigDefinition) {
    auto& descriptor = rigDefinition.descriptor;
    const tdm::coord_sys srcCoordinateSystem = toTdm({descriptor.xAxis, descriptor.yAxis, descriptor.zAxis});
    const tdm::rot_seq srcRotationSequence = toTdm(descriptor.rotationSequence);
    const tdm::rot_sign srcRotationSigns = toTdm({descriptor.rotationSignX, descriptor.rotationSignY, descriptor.rotationSignZ});
    const FaceWindingOrder srcFaceWindingOrder = descriptor.faceWindingOrder;

    convertSplitJointsRotations(rigDefinition,
                                srcCoordinateSystem,
                                srcRotationSequence,
                                srcRotationSigns,
                                toTdm(dstCoordinateSystem),
                                toTdm(dstRotationSequence),
                                toTdm(dstRotationSigns));
    convertFaceWinding(rigDefinition, srcCoordinateSystem, srcFaceWindingOrder, toTdm(dstCoordinateSystem), dstFaceWindingOrder);

    descriptor.xAxis = dstCoordinateSystem.xAxis;
    descriptor.yAxis = dstCoordinateSystem.yAxis;
    descriptor.zAxis = dstCoordinateSystem.zAxis;
    descriptor.rotationSequence = dstRotationSequence;
    descriptor.rotationSignX = dstRotationSigns.x;
    descriptor.rotationSignY = dstRotationSigns.y;
    descriptor.rotationSignZ = dstRotationSigns.z;
    descriptor.faceWindingOrder = dstFaceWindingOrder;
    // No file version handling is needed here: the writer always emits the latest file
    // version, so the updated conventions are serialized regardless of the loaded version.
}

}  // namespace rdf
