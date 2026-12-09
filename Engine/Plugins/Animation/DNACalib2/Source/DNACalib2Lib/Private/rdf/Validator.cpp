// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdf/Validator.h"

#include "rdf/RigDefinitionReader.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

// Animated maps
const sc::StatusCode AnimatedMapTextureMapIndexOORError{
    2020,
    "Animated map %hu references texture map %hu, but texture map count is %hu."};
const sc::StatusCode AnimatedMapTextureMaskIndexOORError{
    2021,
    "Animated map %hu references texture mask %hu, but texture mask count is %hu."};

// GUI to Raw mapping
const sc::StatusCode GUIToRawMappingGUIControlIndexOORError{
    2022,
    "GUI to raw mapping %hu references GUI control %hu, but GUI control count is %hu."};
const sc::StatusCode GUIToRawMappingRawControlIndexOORError{
    2023,
    "GUI to raw mapping %hu references raw control %hu, but raw control count is %hu."};

// Expressions
const sc::StatusCode ExpressionExportedWithoutControlError{
    2024,
    "Expression %hu %s is exported to rig, but does not reference a control."};
const sc::StatusCode ExpressionControlIndexOORError{2025, "Expression %hu references control %hu, but control count is %hu."};
const sc::StatusCode ExpressionSplitFuncIndexOORError{
    2026,
    "Expression %hu references split function index %hu, but split function count is %hu."};
const sc::StatusCode ExpressionSubtractFuncIndexOORError{
    2027,
    "Expression %hu references subtract function index %hu, but subtract function count is %hu."};
const sc::StatusCode ExpressionSumFuncIndexOORError{
    2028,
    "Expression %hu references sum function index %hu, but sum function count is %hu."};
const sc::StatusCode ExpressionPhaseFuncIndexOORError{
    2029,
    "Expression %hu references phase function index %hu, but phase function count is %hu."};
const sc::StatusCode ExpressionMeshDeformationSizeMismatchError{
    2030,
    "Expression %hu mesh indices size %u does not match deformation types size %u."};
const sc::StatusCode ExpressionMeshIndexOORError{2031, "Expression %hu references mesh index %hu, but mesh count is %hu."};
const sc::StatusCode ExpressionAnimatedMapIndexOORError{
    2032,
    "Expression %hu references animated map index %hu, but animated map count is %hu."};
const sc::StatusCode ExpressionRegionIndexOORError{2033, "Expression %hu references region index %hu, but region count is %hu."};
const sc::StatusCode ExpressionJointIndexOORError{2034, "Expression %hu references joint index %hu, but joint count is %hu."};

// Functions
const sc::StatusCode SplitFuncSourceExprOORError{
    2035,
    "Split expression function %hu references expression %hu, but expression count is %hu."};
const sc::StatusCode SplitFuncSplitJointOORError{
    2036,
    "Split expression function %hu references split joint %hu, but split joint count is %hu."};
const sc::StatusCode SplitFuncSplitMapOORError{
    2037,
    "Split expression function %hu references split map %hu, but split map count is %hu."};
const sc::StatusCode SubtractFuncMinuendOORError{
    2038,
    "Subtract expression function %hu references expression %hu, but expression count is %hu."};
const sc::StatusCode SubtractFuncSubtrahendOORError{
    2039,
    "Subtract expression function %hu references expression %hu, but expression count is %hu."};
const sc::StatusCode SumFuncExprOORError{2040,
                                         "Sum expression function %hu references expression %hu, but expression count is %hu."};
const sc::StatusCode PhaseFuncSourceExprOORError{
    2041,
    "Phase expression function %hu references expression %hu, but expression count is %hu."};
const sc::StatusCode PhaseFuncNameMismatchError{2042,
                                                "Phase expression function %hu references expression %hu, but expression name is "
                                                "not correct: %s, expected the following: %s_ph%hu"};

// Joint groups
const sc::StatusCode JointGroupDuplicateJointError{2043, "Joint group %hu has duplicates of joint %hu"};
const sc::StatusCode JointGroupJointOORError{2044, "Joint group %hu references joint %hu, but joint count is %hu"};

// Joint hierarchy
const sc::StatusCode JointHierarchyParentOORError{2045,
                                                  "Joint %hu in joint hierarchy has parent joint %hu, but joint count is %hu"};
const sc::StatusCode JointHierarchyRootCountError{2046, "Number of root joints in joint hierarchy is %hu instead of 1."};

// LOD
const sc::StatusCode LODAnimatedMapIndexOORError{2047,
                                                 "LOD %hu references animated map index %hu, but animated map count is %hu"};
const sc::StatusCode LODJointIndexOORError{2048, "LOD %hu references joint index %hu, but joint count is %hu"};
const sc::StatusCode LODMeshIndexOORError{2049, "LOD %hu references mesh index %hu, but mesh count is %hu"};
const sc::StatusCode LODPSDNetIndexOORError{2050, "LOD %hu references PSD net index %hu, but PSD net count is %hu"};

// Mesh
const sc::StatusCode MeshShaderIndexOORError{2051, "Mesh %hu references shader index: %hu, but shader count is %hu."};

// Mix regions
const sc::StatusCode MixRegionJointIndexOORError{2052, "Mix region %hu references joint index %hu, but joint count is %hu"};
const sc::StatusCode MixRegionSplitMapIndexOORError{2053,
                                                    "Mix region %hu references split map index %hu, but split map count is %hu"};

// PSD definitions
const sc::StatusCode PSDDefComplexExprOORError{
    2054,
    "PSD definition %hu references complex expression index %hu, but expression count is %hu"};
const sc::StatusCode PSDDefTargetExprOORError{
    2055,
    "PSD definition %hu references target expression index %hu, but expression count is %hu"};
const sc::StatusCode PSDDefCorrectiveExprOORError{
    2056,
    "PSD definition %hu references corrective expression index %hu, but expression count is %hu"};
const sc::StatusCode PSDDefComplexTypeNotSumError{2057, "Function type for complex expression %s is not Sum, but %s"};
const sc::StatusCode PSDDefTargetTypeNotNoOpError{2058, "Function type for target expression %s is not NoOperation, but %s"};
const sc::StatusCode PSDDefCorrectiveTypeNotSubtractError{2059,
                                                          "Function type for corrective expression %s is not Subtract, but %s"};

// PSD nets
const sc::StatusCode PSDNetNameMismatchError{
    2060,
    "Name of PSD net %s does not contain the name of its corresponding PSD definition %s."};
const sc::StatusCode PSDNetComplexNotSumTypeError{2061, "Expression %s related to PSD net %hu has %hu type instead of Sum."};
const sc::StatusCode PSDNetOutputNotCorrectiveError{2062,
                                                    "Output expression %s in PSD net %hu has %hu type instead of Corrective."};
const sc::StatusCode PSDNetSplitInputNotSplitError{
    2063,
    "PSD net %hu %s references input expression %s, which is Split expression, but its function type is not Split."};
const sc::StatusCode PSDNetInputExprNotInComplexSumError{
    2110,
    "PSD net %hu (%s) has no input expression matching any input of complex expression %hu's sum function"};

// RBF
const sc::StatusCode RBFSolverInputJointOORError{2064, "RBF solver %hu references input joint index %hu, but joint count is %hu"};
const sc::StatusCode RBFSolverOutputPoseOORError{2065,
                                                 "RBF solver %hu references output pose index %hu, but RBF pose count is %hu"};
const sc::StatusCode RBFSolverAttrSizeMismatchError{
    2066,
    "RBF solver %hu has input joint attributes whose count %u does not match the number of input joints %u."};
const sc::StatusCode RBFSolverAttrReprSizeMismatchError{
    2067,
    "RBF solver %hu has input joint attribute representations whose count %u does not match the number of input joints %u."};
const sc::StatusCode RBFSolverAttrReprNotVectorError{
    2068,
    "RBF solver %hu has input joint %hu with attribute %s, but its joint attribute representation is %s instead of Vector."};
const sc::StatusCode RBFSolverRotationReprInvalidError{2069,
                                                       "RBF solver %hu has input joint %hu with attribute %s, but its joint "
                                                       "attribute representation is %s instead of EulerAngles or Quaternion."};
const sc::StatusCode RBFSolverAttrTypeInvalidError{
    2070,
    "RBF solver %hu has input joint %hu with attribute %s which is not Translation, Rotation or Scale, instead it is %s."};
const sc::StatusCode RBFPoseInputRawControlOORError{
    2071,
    "RBF pose %hu references input raw control index %hu, but raw control count is %hu"};
const sc::StatusCode RBFPoseOutputExpressionOORError{
    2072,
    "RBF pose %hu references output expression index %hu, but expression count is %hu"};

// Regions
const sc::StatusCode RegionJointIndexOORError{2073, "Region %hu references joint index %hu, but joint count is %hu"};
const sc::StatusCode RegionDuplicateNameError{2116, "Region %hu has the same name %s as region %hu."};

// Shaders
const sc::StatusCode ShaderParameterIndexOORError{2074,
                                                  "Shader %hu references parameter index %hu, but shader parameter count is %hu"};
const sc::StatusCode ShaderInputIndexOORError{2075, "Shader %hu references input index %hu, but shader input count is %hu"};
const sc::StatusCode ShaderInputTextureMapIndexOORError{
    2076,
    "Shader input %hu in shader %hu references texture map %hu, but texture map count is %hu"};

// Skin transfer
const sc::StatusCode SkinTransferGeometryMeshOORError{
    2077,
    "Skin transfer %hu references geometry mesh index %hu, but mesh count is %hu"};
const sc::StatusCode SkinTransferTargetMeshOORError{2078,
                                                    "Skin transfer %hu references target mesh index %hu, but mesh count is %hu"};
const sc::StatusCode SkinTransferSourceMeshOORError{2079,
                                                    "Skin transfer %hu references source mesh index %hu, but mesh count is %hu"};
const sc::StatusCode SkinTransferMappingTargetJointOORError{
    2080,
    "Skin transfer %hu, mapping %hu references target joint index %hu, but joint count is %hu"};
const sc::StatusCode SkinTransferMappingSourceJointOORError{
    2081,
    "Skin transfer %hu, mapping %hu references source joint index %hu, but joint count is %hu"};

// Split joints
const sc::StatusCode SplitJointGroupIndexOORError{
    2082,
    "Split joint %hu references joint group index %hu, but joint group count is %hu"};
const sc::StatusCode SplitJointMultiplierRangeError{
    2083,
    "Split joint %hu has joint group multiplier (%f) that is not in [0, 1] range."};

// Split maps
const sc::StatusCode SplitMapMeshIndexOORError{2084, "Split map %hu references mesh index %hu, but mesh count is %hu"};
const sc::StatusCode SplitMapWeightRangeError{2085, "Split map %hu has weight (%f) for vertex %u that is not in [0, 1] range."};

// Symmetry joints
const sc::StatusCode SymmetryJointMappingSideSizeMismatchError{
    2086,
    "Number of symmetry joint mappings %u does not match the number of symmetry joint sides %u"};
const sc::StatusCode SymmetryJointMappingCountMismatchError{
    2087,
    "Number of symmetry joint mappings and sides %u does not match the number of joints %hu"};
const sc::StatusCode SymmetryJointSideCenterOrNoSymmetryError{
    2088,
    "Joint side for joint %hu without symmetric joint is not Center or NoSymmetry, instead it is %s"};
const sc::StatusCode SymmetryJointReciprocityError{
    2089,
    "Joint %hu has symmetric joint %hu, however, its symmetric joint is not %hu but %hu."};
const sc::StatusCode SymmetryJointSideLeftOrRightError{
    2090,
    "Joint side for joint %hu with symmetric joint is not Left or Right, instead it is %s"};

// Symmetry meshes
const sc::StatusCode SymmetryMeshIndexOORError{2091, "Symmetry mesh %hu references mesh index %hu, but mesh count is %hu"};
const sc::StatusCode SymmetryMeshVertexMappingSideSizeMismatchError{
    2092,
    "Number of symmetry mesh vertex mappings %u does not match the number of symmetry mesh vertex sides %u"};
const sc::StatusCode SymmetryMeshVertexMappingCountMismatchError{
    2093,
    "Number of symmetry mesh vertex mappings and sides %u does not match the number of vertices in mesh %hu, %s(%u)."};
const sc::StatusCode SymmetryMeshVertexSideCenterOrNoSymmetryError{
    2094,
    "Mesh vertex side for vertex %u without symmetric vertex is not Center or NoSymmetry, instead it is %s"};
const sc::StatusCode SymmetryMeshVertexReciprocityError{
    2095,
    "Vertex %u has symmetric vertex %u, however, its symmetric vertex is not %u, but %u."};
const sc::StatusCode SymmetryMeshVertexSideLeftOrRightError{
    2096,
    "Mesh vertex side for vertex %u with symmetric vertex is not Left or Right, instead it is %s"};

// Texture maps
const sc::StatusCode TextureMapTypeIndexOORError{
    2097,
    "Texture map %hu references texture map type %hu, but texture map type count is %hu"};

// Twist / Swing
const sc::StatusCode TwistInputJointOORError{2098,
                                             "Twist parameter %hu references input joint index %hu, but joint count is %hu"};
const sc::StatusCode TwistOutputJointOORError{2099,
                                              "Twist parameter %hu references output joint index %hu, but joint count is %hu"};
const sc::StatusCode SwingInputJointOORError{2100,
                                             "Swing parameter %hu references input joint index %hu, but joint count is %hu"};
const sc::StatusCode SwingOutputJointOORError{2101,
                                              "Swing parameter %hu references output joint index %hu, but joint count is %hu"};

// PSD controls / nets
const sc::StatusCode PSDControlNoCorrespondingNet{2102, "PSD control %s does not have a corresponding PSD net."};
const sc::StatusCode PSDNetNoCorrespondingControl{2103, "PSD net %s does not have a corresponding PSD control."};

namespace {

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wglobal-constructors"
#endif
sc::StatusProvider status{AnimatedMapTextureMapIndexOORError,
                          AnimatedMapTextureMaskIndexOORError,

                          GUIToRawMappingGUIControlIndexOORError,
                          GUIToRawMappingRawControlIndexOORError,

                          ExpressionExportedWithoutControlError,
                          ExpressionControlIndexOORError,
                          ExpressionSplitFuncIndexOORError,
                          ExpressionSubtractFuncIndexOORError,
                          ExpressionSumFuncIndexOORError,
                          ExpressionPhaseFuncIndexOORError,
                          ExpressionMeshDeformationSizeMismatchError,
                          ExpressionMeshIndexOORError,
                          ExpressionAnimatedMapIndexOORError,
                          ExpressionRegionIndexOORError,
                          ExpressionJointIndexOORError,

                          SplitFuncSourceExprOORError,
                          SplitFuncSplitJointOORError,
                          SplitFuncSplitMapOORError,
                          SubtractFuncMinuendOORError,
                          SubtractFuncSubtrahendOORError,
                          SumFuncExprOORError,
                          PhaseFuncSourceExprOORError,
                          PhaseFuncNameMismatchError,

                          JointGroupDuplicateJointError,
                          JointGroupJointOORError,

                          JointHierarchyParentOORError,
                          JointHierarchyRootCountError,

                          LODAnimatedMapIndexOORError,
                          LODJointIndexOORError,
                          LODMeshIndexOORError,
                          LODPSDNetIndexOORError,

                          MeshShaderIndexOORError,

                          MixRegionJointIndexOORError,
                          MixRegionSplitMapIndexOORError,

                          PSDDefComplexExprOORError,
                          PSDDefTargetExprOORError,
                          PSDDefCorrectiveExprOORError,
                          PSDDefComplexTypeNotSumError,
                          PSDDefTargetTypeNotNoOpError,
                          PSDDefCorrectiveTypeNotSubtractError,

                          PSDNetNameMismatchError,
                          PSDNetComplexNotSumTypeError,
                          PSDNetOutputNotCorrectiveError,
                          PSDNetSplitInputNotSplitError,
                          PSDNetInputExprNotInComplexSumError,

                          RBFSolverInputJointOORError,
                          RBFSolverOutputPoseOORError,
                          RBFSolverAttrSizeMismatchError,
                          RBFSolverAttrReprSizeMismatchError,
                          RBFSolverAttrReprNotVectorError,
                          RBFSolverRotationReprInvalidError,
                          RBFSolverAttrTypeInvalidError,
                          RBFPoseInputRawControlOORError,
                          RBFPoseOutputExpressionOORError,

                          RegionJointIndexOORError,
                          RegionDuplicateNameError,

                          ShaderParameterIndexOORError,
                          ShaderInputIndexOORError,
                          ShaderInputTextureMapIndexOORError,

                          SkinTransferGeometryMeshOORError,
                          SkinTransferTargetMeshOORError,
                          SkinTransferSourceMeshOORError,
                          SkinTransferMappingTargetJointOORError,
                          SkinTransferMappingSourceJointOORError,

                          SplitJointGroupIndexOORError,
                          SplitJointMultiplierRangeError,

                          SplitMapMeshIndexOORError,
                          SplitMapWeightRangeError,

                          SymmetryJointMappingSideSizeMismatchError,
                          SymmetryJointMappingCountMismatchError,
                          SymmetryJointSideCenterOrNoSymmetryError,
                          SymmetryJointReciprocityError,
                          SymmetryJointSideLeftOrRightError,

                          SymmetryMeshIndexOORError,
                          SymmetryMeshVertexMappingSideSizeMismatchError,
                          SymmetryMeshVertexMappingCountMismatchError,
                          SymmetryMeshVertexSideCenterOrNoSymmetryError,
                          SymmetryMeshVertexReciprocityError,
                          SymmetryMeshVertexSideLeftOrRightError,

                          TextureMapTypeIndexOORError,

                          TwistInputJointOORError,
                          TwistOutputJointOORError,
                          SwingInputJointOORError,
                          SwingOutputJointOORError,

                          PSDControlNoCorrespondingNet,
                          PSDNetNoCorrespondingControl};
#ifdef __clang__
    #pragma clang diagnostic pop
#endif

}  // namespace

const char* getSymmetrySideName(const rdf::SymmetrySide& side) {
    switch (side) {
    case rdf::SymmetrySide::Center:
        return "Center";
    case rdf::SymmetrySide::Left:
        return "Left";
    case rdf::SymmetrySide::NoSymmetry:
        return "NoSymmetry";
    case rdf::SymmetrySide::Right:
        return "Right";
    case rdf::SymmetrySide::Unspecified:
        return "Unspecified";
    default:
        return "Unspecified";
    }
}

const char* getExpressionFunctionTypeName(const rdf::ExpressionFunctionType& type) {
    switch (type) {
    case rdf::ExpressionFunctionType::NoOperation:
        return "NoOperation";
    case rdf::ExpressionFunctionType::Phase:
        return "Phase";
    case rdf::ExpressionFunctionType::Split:
        return "Split";
    case rdf::ExpressionFunctionType::Subtract:
        return "Subtract";
    case rdf::ExpressionFunctionType::Sum:
        return "Sum";
    case rdf::ExpressionFunctionType::Unspecified:
        return "Unspecified";
    default:
        return "Unspecified";
    }
}

const char* getJointAttributeTypeName(const rdf::JointAttributeType& type) {
    switch (type) {
    case rdf::JointAttributeType::Translation:
        return "Translation";
    case rdf::JointAttributeType::Rotation:
        return "Rotation";
    case rdf::JointAttributeType::Scale:
        return "Scale";
    case rdf::JointAttributeType::Unspecified:
        return "Unspecified";
    default:
        return "Unspecified";
    }
}

const char* getJointAttributeRepresentationName(const rdf::JointAttributeRepresentation& type) {
    switch (type) {
    case rdf::JointAttributeRepresentation::Vector:
        return "Vector";
    case rdf::JointAttributeRepresentation::EulerAngles:
        return "EulerAngles";
    case rdf::JointAttributeRepresentation::Quaternion:
        return "Quaternion";
    case rdf::JointAttributeRepresentation::Unspecified:
        return "Unspecified";
    default:
        return "Unspecified";
    }
}

bool verifyAnimatedMapData(const rdf::RigDefinitionReader* reader) {
    const auto animatedMapCount = reader->getAnimatedMapCount();
    const auto textureMapCount = reader->getTextureMapCount();
    const auto textureMaskCount = reader->getTextureMaskCount();

    for (std::uint16_t i = 0; i < animatedMapCount; ++i) {
        const auto index = reader->getAnimatedMapTextureMapIndex(i);
        if (index >= textureMapCount) {
            status.set(AnimatedMapTextureMapIndexOORError, i, index, textureMapCount);
            return false;
        }

        const auto& indices = reader->getAnimatedMapTextureMaskIndices(i);
        for (std::uint16_t ii = 0; ii < indices.size(); ++ii) {
            if (indices[ii] >= textureMaskCount) {
                status.set(AnimatedMapTextureMaskIndexOORError, i, indices[ii], textureMaskCount);
                return false;
            }
        }
    }
    return true;
}

std::uint16_t getRawControlCount(const rdf::RigDefinitionReader* reader) {
    const auto controlCount = reader->getControlCount();
    std::uint16_t rawControlCount = {};
    for (std::uint16_t controlIndex = {}; controlIndex < controlCount; ++controlIndex) {
        if (reader->getControlType(controlIndex) == rdf::ControlType::Raw) {
            ++rawControlCount;
        }
    }
    return rawControlCount;
}

bool verifyControlData(const rdf::RigDefinitionReader* reader) {
    const auto guiControlCount = reader->getGUIControlCount();
    const auto rawControlCount = getRawControlCount(reader);

    for (std::uint16_t i = 0; i < reader->getGUIToRawCount(); ++i) {
        const auto guiIndex = reader->getGUIToRawInputIndex(i);
        const auto rawIndex = reader->getGUIToRawOutputIndex(i);
        if (guiIndex >= guiControlCount) {
            status.set(GUIToRawMappingGUIControlIndexOORError, i, guiIndex, guiControlCount);
            return false;
        }
        if (rawIndex >= rawControlCount) {
            status.set(GUIToRawMappingRawControlIndexOORError, i, rawIndex, rawControlCount);
            return false;
        }
    }
    return true;
}

bool verifyExpressionData(const rdf::RigDefinitionReader* reader,
                          UnorderedMap<std::uint16_t, std::uint16_t>& phaseFunctionToExpressionMap) {
    const auto animatedMapCount = reader->getAnimatedMapCount();
    const auto expressionCount = reader->getExpressionCount();
    const auto controlCount = reader->getControlCount();
    const auto splitFunctionCount = reader->getSplitExpressionFunctionCount();
    const auto subtractFunctionCount = reader->getSubtractExpressionFunctionCount();
    const auto sumFunctionCount = reader->getSumExpressionFunctionCount();
    const auto phaseFunctionCount = reader->getPhaseExpressionFunctionCount();
    const auto regionCount = reader->getRegionCount();
    const auto meshCount = reader->getMeshCount();

    for (std::uint16_t i = 0; i < expressionCount; ++i) {
        const auto controlIndex = reader->getExpressionControlIndex(i);
        const auto functionIndex = reader->getExpressionFunctionIndex(i);
        const auto functionType = reader->getExpressionFunctionType(i);
        const auto& meshIndices = reader->getExpressionMeshIndices(i);
        const auto& deformationTypes = reader->getExpressionMeshDeformationTypes(i);
        const auto& animatedMapIndices = reader->getExpressionAnimatedMapIndices(i);
        const auto& regionIndices = reader->getExpressionRegionIndices(i);
        const auto isExported = reader->getExpressionExportedToRig(i);

        if (controlIndex == std::numeric_limits<std::uint16_t>::max()) {
            if (isExported) {
                status.set(ExpressionExportedWithoutControlError, i, reader->getExpressionName(i).c_str());
                return false;
            }
        }

        if ((controlIndex >= controlCount) && (controlIndex != std::numeric_limits<std::uint16_t>::max())) {
            status.set(ExpressionControlIndexOORError, i, controlIndex, controlCount);
            return false;
        }

        if (functionType == rdf::ExpressionFunctionType::Split) {
            if (functionIndex >= splitFunctionCount) {
                status.set(ExpressionSplitFuncIndexOORError, i, functionIndex, splitFunctionCount);
                return false;
            }
        }
        if (functionType == rdf::ExpressionFunctionType::Subtract) {
            if (functionIndex >= subtractFunctionCount) {
                status.set(ExpressionSubtractFuncIndexOORError, i, functionIndex, subtractFunctionCount);
                return false;
            }
        }
        if (functionType == rdf::ExpressionFunctionType::Sum) {
            if (functionIndex >= sumFunctionCount) {
                status.set(ExpressionSumFuncIndexOORError, i, functionIndex, sumFunctionCount);
                return false;
            }
        }
        if (functionType == rdf::ExpressionFunctionType::Phase) {
            if (functionIndex >= phaseFunctionCount) {
                status.set(ExpressionPhaseFuncIndexOORError, i, functionIndex, phaseFunctionCount);
                return false;
            }
            phaseFunctionToExpressionMap[functionIndex] = i;
        }

        if (meshIndices.size() != deformationTypes.size()) {
            status.set(ExpressionMeshDeformationSizeMismatchError,
                       i,
                       static_cast<std::uint32_t>(meshIndices.size()),
                       static_cast<std::uint32_t>(deformationTypes.size()));
            return false;
        }

        for (std::uint16_t ii = 0; ii < meshIndices.size(); ++ii) {
            if (meshIndices[ii] >= meshCount) {
                status.set(ExpressionMeshIndexOORError, i, meshIndices[ii], meshCount);
                return false;
            }
        }

        for (std::uint16_t ii = 0; ii < animatedMapIndices.size(); ++ii) {
            if (animatedMapIndices[ii] >= animatedMapCount) {
                status.set(ExpressionAnimatedMapIndexOORError, i, animatedMapIndices[ii], animatedMapCount);
                return false;
            }
        }

        for (std::uint16_t ii = 0; ii < regionIndices.size(); ++ii) {
            if (regionIndices[ii] >= regionCount) {
                status.set(ExpressionRegionIndexOORError, i, regionIndices[ii], regionCount);
                return false;
            }
        }
    }
    return true;
}

// Reading the joints an expression affects populates the reader's joint cache, which indexes by every expression region
// index and PSD definition expression index unchecked, so this runs only after every index verifier has passed.
bool verifyExpressionJointData(const rdf::RigDefinitionReader* reader) {
    const auto expressionCount = reader->getExpressionCount();
    const auto jointCount = reader->getJointCount();

    for (std::uint16_t i = 0; i < expressionCount; ++i) {
        const auto& jointsAffected = reader->getJointIndicesAffectedByExpression(i);
        for (std::uint16_t ii = 0; ii < jointsAffected.size(); ++ii) {
            if (jointsAffected[ii] >= jointCount) {
                status.set(ExpressionJointIndexOORError, i, jointsAffected[ii], jointCount);
                return false;
            }
        }
    }
    return true;
}

bool verifyFunctionData(const rdf::RigDefinitionReader* reader,
                        UnorderedMap<std::uint16_t, std::uint16_t>& phaseFunctionToExpressionMap) {
    const auto expressionCount = reader->getExpressionCount();
    const auto splitFunctionCount = reader->getSplitExpressionFunctionCount();
    const auto subtractFunctionCount = reader->getSubtractExpressionFunctionCount();
    const auto sumFunctionCount = reader->getSumExpressionFunctionCount();
    const auto phaseFunctionCount = reader->getPhaseExpressionFunctionCount();
    const auto splitMapCount = reader->getSplitMapCount();
    const auto splitJointsCount = reader->getSplitJointsCount();

    for (std::uint16_t i = 0; i < splitFunctionCount; ++i) {
        const auto srcExprIndex = reader->getSplitExpressionFunctionSourceExpressionIndex(i);
        const auto& splitJointsIndices = reader->getSplitExpressionFunctionSplitJointsIndices(i);
        const auto& splitMapIndices = reader->getSplitExpressionFunctionSplitMapIndices(i);

        if (srcExprIndex >= expressionCount) {
            status.set(SplitFuncSourceExprOORError, i, srcExprIndex, expressionCount);
            return false;
        }

        for (std::uint16_t ii = 0; ii < splitJointsIndices.size(); ++ii) {
            if (splitJointsIndices[ii] >= splitJointsCount) {
                status.set(SplitFuncSplitJointOORError, i, splitJointsIndices[ii], splitJointsCount);
                return false;
            }
        }

        for (std::uint16_t ii = 0; ii < splitMapIndices.size(); ++ii) {
            if (splitMapIndices[ii] >= splitMapCount) {
                status.set(SplitFuncSplitMapOORError, i, splitMapIndices[ii], splitMapCount);
                return false;
            }
        }
    }

    for (std::uint16_t i = 0; i < subtractFunctionCount; ++i) {
        const auto minuendIndex = reader->getSubtractExpressionFunctionMinuendExpressionIndex(i);
        const auto subtrahendIndex = reader->getSubtractExpressionFunctionSubtrahendExpressionIndex(i);
        if (minuendIndex >= expressionCount) {
            status.set(SubtractFuncMinuendOORError, i, minuendIndex, expressionCount);
            return false;
        }
        if (subtrahendIndex >= expressionCount) {
            status.set(SubtractFuncSubtrahendOORError, i, subtrahendIndex, expressionCount);
            return false;
        }
    }

    for (std::uint16_t i = 0; i < sumFunctionCount; ++i) {
        const auto& indices = reader->getSumExpressionFunctionExpressionIndices(i);
        for (std::uint16_t ii = 0; ii < indices.size(); ++ii) {
            if (indices[ii] >= expressionCount) {
                status.set(SumFuncExprOORError, i, indices[ii], expressionCount);
                return false;
            }
        }
    }

    auto isPhaseExprNameValid = [](StringView phaseExpressionName, StringView srcExpressionName, std::uint16_t phaseIndex) {
        char strPhaseIndex[8] = {};
        std::snprintf(strPhaseIndex, sizeof(strPhaseIndex), "%d", phaseIndex);
        const std::size_t phaseIndexLen = std::strlen(strPhaseIndex);
        const char* phComponent = "_ph";
        constexpr std::size_t phComponentLen = sizeof("_ph") - 1ul;

        // len(srcExpressionName) + len("_ph") + len(phaseIndex)
        if (phaseExpressionName.size() != (srcExpressionName.size() + phComponentLen + phaseIndexLen)) {
            return false;
        }

        // if not starts with srcExpressionName
        const auto prefix = phaseExpressionName.subview(0ul, srcExpressionName.size());
        if (prefix != srcExpressionName) {
            return false;
        }

        // if not contains "_ph" right after srcExpressionName
        const auto middle = phaseExpressionName.subview(srcExpressionName.size(), phComponentLen);
        if (middle != StringView{phComponent, phComponentLen}) {
            return false;
        }

        // if not ends with phaseIndex
        const auto suffix = phaseExpressionName.subview(phaseExpressionName.size() - phaseIndexLen, phaseIndexLen);
        if (suffix != StringView{strPhaseIndex, phaseIndexLen}) {
            return false;
        }

        return true;
    };

    for (std::uint16_t i = 0; i < phaseFunctionCount; ++i) {
        const auto srcExprIndex = reader->getPhaseExpressionFunctionSourceExpressionIndex(i);
        if (srcExprIndex >= expressionCount) {
            status.set(PhaseFuncSourceExprOORError, i, srcExprIndex, expressionCount);
            return false;
        }

        const auto phaseExpressionIndex = phaseFunctionToExpressionMap[i];
        const auto phaseExpressionName = reader->getExpressionName(phaseExpressionIndex);
        const auto srcExpressionName = reader->getExpressionName(srcExprIndex);
        const auto phaseIndex = reader->getPhaseExpressionFunctionSourceExpressionPhase(i);
        const std::string expectedName = std::string(*srcExpressionName) + "_ph" + std::to_string(phaseIndex + 1);

        if (!isPhaseExprNameValid(phaseExpressionName, srcExpressionName, static_cast<std::uint16_t>(phaseIndex + 1))) {
            status.set(PhaseFuncNameMismatchError,
                       i,
                       phaseExpressionIndex,
                       phaseExpressionName.c_str(),
                       srcExpressionName.c_str(),
                       phaseIndex + 1);
            return false;
        }
    }
    return true;
}

bool verifyJointGroupData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto jointGroupCount = reader->getJointGroupCount();

    for (std::uint16_t i = 0; i < jointGroupCount; ++i) {
        const auto& indices = reader->getJointGroupJointIndices(i);
        std::unordered_set<std::uint16_t> jointsSet;
        for (std::uint16_t ii = 0; ii < static_cast<std::uint16_t>(indices.size()); ++ii) {
            if (jointsSet.find(indices[ii]) != jointsSet.end()) {
                status.set(JointGroupDuplicateJointError, i, indices[ii]);
                return false;
            }
            if (indices[ii] >= jointCount) {
                status.set(JointGroupJointOORError, i, indices[ii], jointCount);
                return false;
            }
            jointsSet.insert(indices[ii]);
        }
    }
    return true;
}

bool verifyJointData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto& jointHierarchy = reader->getJointHierarchy();
    std::uint16_t rootJointCount = 0;

    for (std::uint16_t i = 0; i < jointHierarchy.size(); ++i) {
        if (i == jointHierarchy[i]) {
            rootJointCount++;
        }
        if (jointHierarchy[i] >= jointCount) {
            status.set(JointHierarchyParentOORError, i, jointHierarchy[i], jointCount);
            return false;
        }
    }
    if (rootJointCount != 1) {
        status.set(JointHierarchyRootCountError, rootJointCount);
        return false;
    }
    return true;
}

bool verifyLODData(const rdf::RigDefinitionReader* reader) {
    const auto animatedMapCount = reader->getAnimatedMapCount();
    const auto jointCount = reader->getJointCount();
    const auto meshCount = reader->getMeshCount();
    const auto psdNetCount = reader->getPSDNetCount();

    for (std::uint16_t i = 0; i < reader->getLODCount(); ++i) {
        const auto& animatedMapIndices = reader->getLODAnimatedMapChannelIndices(i);
        // TODO: See if we need to add blend shape channel indices to MeshReader. Then we could check LODBlendShapeChannelIndices
        // as well.
        const auto& jointIndices = reader->getLODJointIndices(i);
        const auto& meshIndices = reader->getLODMeshIndices(i);
        const auto& psdNetIndices = reader->getLODPSDNetIndices(i);
        for (std::uint16_t ii = 0; ii < animatedMapIndices.size(); ++ii) {
            if (animatedMapIndices[ii] >= animatedMapCount) {
                status.set(LODAnimatedMapIndexOORError, i, animatedMapIndices[ii], animatedMapCount);
                return false;
            }
        }
        for (std::uint16_t ii = 0; ii < jointIndices.size(); ++ii) {
            if (jointIndices[ii] >= jointCount) {
                status.set(LODJointIndexOORError, i, jointIndices[ii], jointCount);
                return false;
            }
        }
        for (std::uint16_t ii = 0; ii < meshIndices.size(); ++ii) {
            if (meshIndices[ii] >= meshCount) {
                status.set(LODMeshIndexOORError, i, meshIndices[ii], meshCount);
                return false;
            }
        }
        for (std::uint16_t ii = 0; ii < psdNetIndices.size(); ++ii) {
            if (psdNetIndices[ii] >= psdNetCount) {
                status.set(LODPSDNetIndexOORError, i, psdNetIndices[ii], psdNetCount);
                return false;
            }
        }
    }
    return true;
}

bool verifyMeshData(const rdf::RigDefinitionReader* reader) {
    const auto meshCount = reader->getMeshCount();
    const auto shaderCount = reader->getShaderCount();

    for (std::uint16_t i = 0; i < meshCount; ++i) {
        const auto shaderIndex = reader->getMeshShaderIndex(i);
        if (shaderIndex >= shaderCount) {
            status.set(MeshShaderIndexOORError, i, shaderIndex, shaderCount);
            return false;
        }
    }
    return true;
}

bool verifyMixRegionData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto splitMapCount = reader->getSplitMapCount();
    const auto mixRegionCount = reader->getMixRegionCount();

    for (std::uint16_t i = 0; i < mixRegionCount; ++i) {
        const auto& jointIndices = reader->getMixRegionJointIndices(i);
        const auto& splitMapIndices = reader->getMixRegionSplitMapIndices(i);
        for (std::uint16_t ii = 0; ii < jointIndices.size(); ++ii) {
            if (jointIndices[ii] >= jointCount) {
                status.set(MixRegionJointIndexOORError, i, jointIndices[ii], jointCount);
                return false;
            }
        }
        for (std::uint16_t ii = 0; ii < splitMapIndices.size(); ++ii) {
            if (splitMapIndices[ii] >= splitMapCount) {
                status.set(MixRegionSplitMapIndexOORError, i, splitMapIndices[ii], splitMapCount);
                return false;
            }
        }
    }
    return true;
}

bool verifyPSDDefinitionData(const rdf::RigDefinitionReader* reader) {
    const auto expressionCount = reader->getExpressionCount();
    const auto psdDefCount = reader->getPSDDefinitionCount();

    for (std::uint16_t i = 0; i < psdDefCount; ++i) {
        const auto cmx = reader->getPSDDefinitionComplexExpressionIndex(i);
        const auto tgt = reader->getPSDDefinitionTargetExpressionIndex(i);
        const auto cor = reader->getPSDDefinitionCorrectiveExpressionIndex(i);
        if (cmx >= expressionCount) {
            status.set(PSDDefComplexExprOORError, i, cmx, expressionCount);
            return false;
        }
        if (tgt >= expressionCount) {
            status.set(PSDDefTargetExprOORError, i, tgt, expressionCount);
            return false;
        }
        if (cor >= expressionCount) {
            status.set(PSDDefCorrectiveExprOORError, i, cor, expressionCount);
            return false;
        }
        if (reader->getExpressionFunctionType(cmx) != rdf::ExpressionFunctionType::Sum) {
            status.set(PSDDefComplexTypeNotSumError,
                       reader->getExpressionName(cmx).c_str(),
                       getExpressionFunctionTypeName(reader->getExpressionFunctionType(cmx)));
            return false;
        }
        if (reader->getExpressionFunctionType(tgt) != rdf::ExpressionFunctionType::NoOperation) {
            status.set(PSDDefTargetTypeNotNoOpError,
                       reader->getExpressionName(tgt).c_str(),
                       getExpressionFunctionTypeName(reader->getExpressionFunctionType(tgt)));
            return false;
        }
        if (reader->getExpressionFunctionType(cor) != rdf::ExpressionFunctionType::Subtract) {
            status.set(PSDDefCorrectiveTypeNotSubtractError,
                       reader->getExpressionName(cor).c_str(),
                       getExpressionFunctionTypeName(reader->getExpressionFunctionType(cor)));
            return false;
        }
    }
    return true;
}

bool verifyPSDControlData(const rdf::RigDefinitionReader* reader) {
    Vector<String<char>> psdNetNames;
    const String<char> netSuffix{"_net"};

    auto stripNetName = [&](String<char> name) {
        const auto pos = name.rfind(netSuffix);
        if (pos != String<char>::npos && pos + netSuffix.length() == name.length()) {
            name.erase(pos, netSuffix.length());
        }
        return name;
    };

    for (std::uint16_t i = 0; i < reader->getPSDNetCount(); ++i) {
        psdNetNames.push_back(stripNetName(String<char>{reader->getPSDNetName(i).c_str()}));
    }

    Vector<String<char>> psdControlNames;
    const String<char> corSuffix{"_cor"};
    const String<char> ctrlPrefix{"CTRL_rigLogic."};

    auto stripControlName = [&](String<char> name) {
        const auto posPrefix = name.find(ctrlPrefix);
        if (posPrefix != String<char>::npos) {
            name.erase(posPrefix, ctrlPrefix.length());
        }
        const auto posSuffix = name.rfind(corSuffix);
        if (posSuffix != String<char>::npos && posSuffix + corSuffix.length() == name.length()) {
            name.erase(posSuffix, corSuffix.length());
        }
        return name;
    };

    for (std::uint16_t i = 0; i < reader->getControlCount(); ++i) {
        if (reader->getControlType(i) == rdf::ControlType::PSD) {
            psdControlNames.push_back(stripControlName(String<char>{reader->getControlName(i).c_str()}));
        }
    }

    for (const auto& psdNetName : psdNetNames) {
        if (std::find(psdControlNames.begin(), psdControlNames.end(), psdNetName) == psdControlNames.end()) {
            status.set(PSDNetNoCorrespondingControl, psdNetName.c_str());
            return false;
        }
    }
    for (const auto& psdControlName : psdControlNames) {
        if (std::find(psdNetNames.begin(), psdNetNames.end(), psdControlName) == psdNetNames.end()) {
            status.set(PSDControlNoCorrespondingNet, psdControlName.c_str());
            return false;
        }
    }
    return true;
}

bool verifyPSDNetData(const rdf::RigDefinitionReader* reader) {
    const auto psdNetCount = reader->getPSDNetCount();
    const auto psdDefCount = reader->getPSDDefinitionCount();

    for (std::uint16_t i = 0; i < psdNetCount; ++i) {
        const auto& inputExpressions = reader->getPSDNetInputExpressionIndices(i);
        // TODO: Can we check the input expression multipliers (aka 'PSDNetValues')?
        const auto outputExpression = reader->getPSDNetOutputExpressionIndex(i);
        const auto psdDefIndex = reader->getPSDNetPSDDefinitionIndex(i);
        const auto psdNetName = reader->getPSDNetName(i);
        const auto psdDefName = reader->getPSDDefinitionName(psdDefIndex);
        if (std::strstr(psdNetName.c_str(), psdDefName.c_str()) == nullptr) {
            status.set(PSDNetNameMismatchError, psdNetName.c_str(), psdDefName.c_str());
            return false;
        }
        const auto complexExprIndex = reader->getPSDDefinitionComplexExpressionIndex(psdDefIndex);
        const auto sumFuncIndex = reader->getExpressionFunctionIndex(complexExprIndex);
        if (reader->getExpressionFunctionType(complexExprIndex) != rdf::ExpressionFunctionType::Sum) {
            status.set(PSDNetComplexNotSumTypeError,
                       reader->getExpressionName(complexExprIndex).c_str(),
                       i,
                       static_cast<std::uint16_t>(reader->getExpressionFunctionType(complexExprIndex)));
            return false;
        }

        const auto& complexExpressionIndices = reader->getSumExpressionFunctionExpressionIndices(sumFuncIndex);

        bool found = false;
        for (const auto ie : inputExpressions) {
            const auto inputExpressionType = reader->getExpressionType(ie);
            if (std::find(complexExpressionIndices.begin(), complexExpressionIndices.end(), ie) !=
                complexExpressionIndices.end()) {
                found = true;
                break;
            }

            if ((inputExpressionType == rdf::ExpressionType::Split) ||
                ((inputExpressionType == rdf::ExpressionType::Corrective) &&
                 (reader->getExpressionFunctionType(ie) == rdf::ExpressionFunctionType::Split))) {
                const auto funcIndex = reader->getExpressionFunctionIndex(ie);
                if (reader->getExpressionFunctionType(ie) != rdf::ExpressionFunctionType::Split) {
                    status.set(PSDNetSplitInputNotSplitError, i, psdNetName.c_str(), reader->getExpressionName(ie).c_str());
                }
                const auto srcExprIndex = reader->getSplitExpressionFunctionSourceExpressionIndex(funcIndex);
                if (std::find(complexExpressionIndices.begin(), complexExpressionIndices.end(), srcExprIndex) !=
                    complexExpressionIndices.end()) {
                    found = true;
                    break;
                }
                if (reader->getExpressionType(srcExprIndex) == rdf::ExpressionType::Corrective) {
                    for (std::uint16_t psdi = 0; psdi < psdDefCount; ++psdi) {
                        if (reader->getPSDDefinitionCorrectiveExpressionIndex(psdi) == srcExprIndex) {
                            const auto corSrcCmxIdx = reader->getPSDDefinitionComplexExpressionIndex(psdi);
                            const auto corSrcSumFuncIdx = reader->getExpressionFunctionIndex(corSrcCmxIdx);
                            const auto& corSrcExprIndices = reader->getSumExpressionFunctionExpressionIndices(corSrcSumFuncIdx);

                            std::uint16_t numFound = 0;
                            for (const auto csei : corSrcExprIndices) {
                                if (std::find(complexExpressionIndices.begin(), complexExpressionIndices.end(), csei) !=
                                    complexExpressionIndices.end()) {
                                    numFound++;
                                }
                            }
                            if (numFound == corSrcExprIndices.size()) {
                                found = true;
                                break;
                            }
                        }
                    }
                }
            }

            if ((inputExpressionType == rdf::ExpressionType::Corrective) &&
                (reader->getExpressionFunctionType(ie) == rdf::ExpressionFunctionType::Subtract)) {
                for (std::uint16_t psdi = 0; psdi < psdDefCount; ++psdi) {
                    if (reader->getPSDDefinitionCorrectiveExpressionIndex(psdi) == ie) {
                        const auto corSrcCmxIdx = reader->getPSDDefinitionComplexExpressionIndex(psdi);
                        const auto corSrcSumFuncIdx = reader->getExpressionFunctionIndex(corSrcCmxIdx);
                        const auto& corSrcExprIndices = reader->getSumExpressionFunctionExpressionIndices(corSrcSumFuncIdx);
                        std::uint16_t numFound = 0;
                        for (const auto csei : corSrcExprIndices) {
                            if (std::find(complexExpressionIndices.begin(), complexExpressionIndices.end(), csei) !=
                                complexExpressionIndices.end()) {
                                numFound++;
                            }
                        }
                        if (numFound == corSrcExprIndices.size()) {
                            found = true;
                            break;
                        }
                    }
                }
            }
        }

        if (!found) {
            status.set(PSDNetInputExprNotInComplexSumError, i, psdNetName.c_str(), complexExprIndex);
            return false;
        }

        if (reader->getExpressionType(outputExpression) != rdf::ExpressionType::Corrective) {
            status.set(PSDNetOutputNotCorrectiveError,
                       reader->getExpressionName(outputExpression).c_str(),
                       i,
                       static_cast<std::uint16_t>(reader->getExpressionType(outputExpression)));
            return false;
        }
    }
    return true;
}

bool verifyRBFData(const rdf::RigDefinitionReader* reader) {
    const auto rbfPoseCount = reader->getRBFPoseCount();
    const auto rbfSolverCount = reader->getRBFSolverCount();
    const auto expressionCount = reader->getExpressionCount();
    const auto jointCount = reader->getJointCount();
    const auto rawControlCount = getRawControlCount(reader);

    for (std::uint16_t i = 0; i < rbfSolverCount; ++i) {
        const auto& inputJointIndices = reader->getRBFSolverInputJointIndices(i);
        for (std::uint16_t ii = 0; ii < inputJointIndices.size(); ++ii) {
            if (inputJointIndices[ii] >= jointCount) {
                status.set(RBFSolverInputJointOORError, i, inputJointIndices[ii], jointCount);
                return false;
            }
        }
        const auto& outputPoseIndices = reader->getRBFSolverOutputPoseIndices(i);
        for (std::uint16_t ii = 0; ii < outputPoseIndices.size(); ++ii) {
            if (outputPoseIndices[ii] >= rbfPoseCount) {
                status.set(RBFSolverOutputPoseOORError, i, outputPoseIndices[ii], rbfPoseCount);
                return false;
            }
        }
        const auto& jointAttributes = reader->getRBFSolverInputJointAttributes(i);
        const auto& jointAttributeRepresentations = reader->getRBFSolverInputJointAttributeRepresentations(i);
        if (jointAttributes.size() != inputJointIndices.size()) {
            status.set(RBFSolverAttrSizeMismatchError,
                       i,
                       static_cast<std::uint32_t>(jointAttributes.size()),
                       static_cast<std::uint32_t>(inputJointIndices.size()));
            return false;
        }
        if (jointAttributeRepresentations.size() != inputJointIndices.size()) {
            status.set(RBFSolverAttrReprSizeMismatchError,
                       i,
                       static_cast<std::uint32_t>(jointAttributeRepresentations.size()),
                       static_cast<std::uint32_t>(inputJointIndices.size()));
            return false;
        }
        for (std::uint16_t ii = 0; ii < jointAttributes.size(); ++ii) {
            switch (jointAttributes[ii]) {
            case rdf::JointAttributeType::Translation:
            case rdf::JointAttributeType::Scale:
                if (jointAttributeRepresentations[ii] != rdf::JointAttributeRepresentation::Vector) {
                    status.set(RBFSolverAttrReprNotVectorError,
                               i,
                               inputJointIndices[ii],
                               getJointAttributeTypeName(jointAttributes[ii]),
                               getJointAttributeRepresentationName(jointAttributeRepresentations[ii]));
                    return false;
                }
                break;
            case rdf::JointAttributeType::Rotation:
                if ((jointAttributeRepresentations[ii] != rdf::JointAttributeRepresentation::EulerAngles) &&
                    (jointAttributeRepresentations[ii] != rdf::JointAttributeRepresentation::Quaternion)) {
                    status.set(RBFSolverRotationReprInvalidError,
                               i,
                               inputJointIndices[ii],
                               getJointAttributeTypeName(jointAttributes[ii]),
                               getJointAttributeRepresentationName(jointAttributeRepresentations[ii]));
                    return false;
                }
                break;
            case rdf::JointAttributeType::Unspecified:
            default:
                status.set(RBFSolverAttrTypeInvalidError,
                           i,
                           inputJointIndices[ii],
                           getJointAttributeTypeName(jointAttributes[ii]),
                           getJointAttributeRepresentationName(jointAttributeRepresentations[ii]));
                return false;
            }
        }
    }
    for (std::uint16_t i = 0; i < rbfPoseCount; ++i) {
        const auto& inputRawControlIndices = reader->getRBFPoseInputRawControlIndices(i);
        for (std::uint16_t ii = 0; ii < inputRawControlIndices.size(); ++ii) {
            if (inputRawControlIndices[ii] >= rawControlCount) {
                status.set(RBFPoseInputRawControlOORError, i, inputRawControlIndices[ii], rawControlCount);
                return false;
            }
        }
        const auto& outputExpressionIndices = reader->getRBFPoseOutputExpressionIndices(i);
        for (std::uint16_t ii = 0; ii < outputExpressionIndices.size(); ++ii) {
            if (outputExpressionIndices[ii] >= expressionCount) {
                status.set(RBFPoseOutputExpressionOORError, i, outputExpressionIndices[ii], expressionCount);
                return false;
            }
        }
    }
    return true;
}

bool verifyRegionData(const rdf::RigDefinitionReader* reader) {
    const auto regionCount = reader->getRegionCount();
    const auto jointCount = reader->getJointCount();

    for (std::uint16_t i = 0; i < regionCount; ++i) {
        const auto& regionJointIndices = reader->getRegionJointIndices(i);
        for (std::uint16_t ii = 0; ii < regionJointIndices.size(); ++ii) {
            if (regionJointIndices[ii] >= jointCount) {
                status.set(RegionJointIndexOORError, i, regionJointIndices[ii], jointCount);
                return false;
            }
        }
        // The joint cache maps DNA joint groups back to regions by name, so a repeated name leaves the later region unmapped.
        const auto regionName = reader->getRegionName(i);
        for (std::uint16_t ii = 0; ii < i; ++ii) {
            if (std::strcmp(reader->getRegionName(ii).c_str(), regionName.c_str()) == 0) {
                status.set(RegionDuplicateNameError, i, regionName.c_str(), ii);
                return false;
            }
        }
    }
    return true;
}

bool verifyShaderData(const rdf::RigDefinitionReader* reader) {
    const auto textureMapCount = reader->getTextureMapCount();
    const auto shaderCount = reader->getShaderCount();
    const auto shaderInputCount = reader->getShaderInputCount();
    const auto shaderParameterCount = reader->getShaderParameterCount();

    for (std::uint16_t i = 0; i < shaderCount; ++i) {
        const auto& parameterIndices = reader->getShaderParameterIndices(i);
        for (std::uint16_t ii = 0; ii < parameterIndices.size(); ++ii) {
            if (parameterIndices[ii] >= shaderParameterCount) {
                status.set(ShaderParameterIndexOORError, i, parameterIndices[ii], shaderParameterCount);
                return false;
            }
        }
        const auto& inputIndices = reader->getShaderInputIndices(i);
        for (std::uint16_t ii = 0; ii < inputIndices.size(); ++ii) {
            if (inputIndices[ii] >= shaderInputCount) {
                status.set(ShaderInputIndexOORError, i, inputIndices[ii], shaderInputCount);
                return false;
            }
            const auto textureMapIndex = reader->getShaderInputTextureMapTypeIndex(ii);
            if (textureMapIndex >= textureMapCount) {
                status.set(ShaderInputTextureMapIndexOORError, ii, i, textureMapIndex, textureMapCount);
                return false;
            }
        }
    }
    return true;
}

bool verifySkinTransferData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto meshCount = reader->getMeshCount();
    const auto skinTransferCount = reader->getSkinTransferCount();

    for (std::uint16_t i = 0; i < skinTransferCount; ++i) {
        const auto geoMeshIndex = reader->getSkinTransferGeometryMeshIndex(i);
        const auto tgtMeshIndex = reader->getSkinTransferTargetMeshIndex(i);
        const auto srcMeshIndex = reader->getSkinTransferSourceMeshIndex(i);
        if (geoMeshIndex >= meshCount) {
            status.set(SkinTransferGeometryMeshOORError, i, geoMeshIndex, meshCount);
            return false;
        }
        if (tgtMeshIndex >= meshCount) {
            status.set(SkinTransferTargetMeshOORError, i, tgtMeshIndex, meshCount);
            return false;
        }
        if (srcMeshIndex >= meshCount) {
            status.set(SkinTransferSourceMeshOORError, i, srcMeshIndex, meshCount);
            return false;
        }
        const auto mappingCount = reader->getSkinTransferMappingCount(i);
        for (std::uint16_t ii = 0; ii < mappingCount; ++ii) {
            const auto tgtJointIndex = reader->getSkinTransferTargetJointIndex(i, ii);
            const auto& srcJointIndices = reader->getSkinTransferSourceJointIndices(i, ii);
            if (tgtJointIndex >= jointCount) {
                status.set(SkinTransferMappingTargetJointOORError, i, ii, tgtJointIndex, jointCount);
                return false;
            }
            for (const auto index : srcJointIndices) {
                if (index >= jointCount) {
                    status.set(SkinTransferMappingSourceJointOORError, i, ii, index, jointCount);
                    return false;
                }
            }
        }
    }
    return true;
}

bool verifySplitJointsData(const rdf::RigDefinitionReader* reader) {
    const auto jointGroupCount = reader->getJointGroupCount();
    const auto splitJointsCount = reader->getSplitJointsCount();

    for (std::uint16_t i = 0; i < splitJointsCount; ++i) {
        const auto jointGroupIndex = reader->getSplitJointsJointGroupIndex(i);
        const auto multiplier = reader->getSplitJointsMultiplier(i);
        if (jointGroupIndex >= jointGroupCount) {
            status.set(SplitJointGroupIndexOORError, i, jointGroupIndex, jointGroupCount);
            return false;
        }
        // TODO: Is this a requirement?
        if (((multiplier < 0.0f) && (std::fabs(multiplier) > 1e-9f)) || (multiplier > 1.0f)) {
            status.set(SplitJointMultiplierRangeError, i, multiplier);
            return false;
        }
    }
    return true;
}

bool verifySplitMapData(const rdf::RigDefinitionReader* reader) {
    const auto meshCount = reader->getMeshCount();
    const auto splitMapCount = reader->getSplitMapCount();

    for (std::uint16_t i = 0; i < splitMapCount; ++i) {
        const auto meshIndex = reader->getSplitMapMeshIndex(i);
        if (meshIndex >= meshCount) {
            status.set(SplitMapMeshIndexOORError, i, meshIndex, meshCount);
            return false;
        }
        const auto& weights = reader->getSplitMapWeights(i);
        for (std::uint32_t ii = 0; ii < weights.size(); ++ii) {
            // TODO: Is this a requirement?
            if (((weights[ii] < 0.0f) && (std::fabs(weights[ii]) > 1e-9f)) || (weights[ii] > 1.0f)) {
                status.set(SplitMapWeightRangeError, i, weights[ii], ii);
                return false;
            }
        }
    }
    return true;
}

bool verifySymmetryJointsData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto& symmetryJointMappings = reader->getSymmetryJointMappings();
    const auto& symmetryJointSides = reader->getSymmetryJointSides();

    if (symmetryJointMappings.size() != symmetryJointSides.size()) {
        status.set(SymmetryJointMappingSideSizeMismatchError,
                   static_cast<std::uint32_t>(symmetryJointMappings.size()),
                   static_cast<std::uint32_t>(symmetryJointSides.size()));
        return false;
    }
    if (symmetryJointMappings.size() != jointCount) {
        status.set(SymmetryJointMappingCountMismatchError, static_cast<std::uint32_t>(symmetryJointMappings.size()), jointCount);
        return false;
    }

    for (std::uint16_t i = 0; i < symmetryJointMappings.size(); ++i) {
        const auto jointSide = symmetryJointSides[i];
        const auto symmetricJoint = symmetryJointMappings[i];
        if (symmetricJoint == i) {
            if ((jointSide != rdf::SymmetrySide::Center) && (jointSide != rdf::SymmetrySide::NoSymmetry)) {
                status.set(SymmetryJointSideCenterOrNoSymmetryError, i, getSymmetrySideName(jointSide));
                return false;
            }
        }
        if (symmetryJointMappings[symmetricJoint] != i) {
            status.set(SymmetryJointReciprocityError, i, symmetricJoint, i, symmetryJointMappings[symmetricJoint]);
            return false;
        }
        if ((symmetricJoint != i) && ((jointSide != rdf::SymmetrySide::Left) && (jointSide != rdf::SymmetrySide::Right))) {
            status.set(SymmetryJointSideLeftOrRightError, i, getSymmetrySideName(jointSide));
            return false;
        }
    }
    return true;
}

bool verifySymmetryMeshData(const rdf::RigDefinitionReader* reader) {
    const auto meshCount = reader->getMeshCount();
    const auto symmetryMeshCount = reader->getSymmetryMeshCount();

    for (std::uint16_t i = 0; i < symmetryMeshCount; ++i) {
        const auto meshIndex = reader->getSymmetryMeshMeshIndex(i);
        if (meshIndex >= meshCount) {
            status.set(SymmetryMeshIndexOORError, i, meshIndex, meshCount);
            return false;
        }
        const auto& symmetryMeshVertexMappings = reader->getSymmetryMeshVertexMappings(i);
        const auto& symmetryMeshVertexSides = reader->getSymmetryMeshVertexSides(i);
        if (symmetryMeshVertexMappings.size() != symmetryMeshVertexSides.size()) {
            status.set(SymmetryMeshVertexMappingSideSizeMismatchError,
                       static_cast<std::uint32_t>(symmetryMeshVertexMappings.size()),
                       static_cast<std::uint32_t>(symmetryMeshVertexSides.size()));
            return false;
        }
        if (symmetryMeshVertexMappings.size() != reader->getMeshVertexCount(meshIndex)) {
            status.set(SymmetryMeshVertexMappingCountMismatchError,
                       static_cast<std::uint32_t>(symmetryMeshVertexMappings.size()),
                       meshIndex,
                       reader->getMeshName(meshIndex).c_str(),
                       reader->getMeshVertexCount(meshIndex));
            return false;
        }

        for (std::uint32_t ii = 0; ii < symmetryMeshVertexMappings.size(); ++ii) {
            const auto meshVertexSide = symmetryMeshVertexSides[ii];
            const auto symmetricVertex = symmetryMeshVertexMappings[ii];
            if (symmetricVertex == ii) {
                if ((meshVertexSide != rdf::SymmetrySide::Center) && (meshVertexSide != rdf::SymmetrySide::NoSymmetry)) {
                    status.set(SymmetryMeshVertexSideCenterOrNoSymmetryError, ii, getSymmetrySideName(meshVertexSide));
                    return false;
                }
            }
            if (symmetryMeshVertexMappings[symmetricVertex] != ii) {
                status.set(SymmetryMeshVertexReciprocityError,
                           ii,
                           symmetricVertex,
                           ii,
                           symmetryMeshVertexMappings[symmetricVertex]);
                return false;
            }
            if ((symmetricVertex != ii) &&
                ((meshVertexSide != rdf::SymmetrySide::Left) && (meshVertexSide != rdf::SymmetrySide::Right))) {
                status.set(SymmetryMeshVertexSideLeftOrRightError, ii, getSymmetrySideName(meshVertexSide));
                return false;
            }
        }
    }
    return true;
}

bool verifyTextureMapData(const rdf::RigDefinitionReader* reader) {
    const auto textureMapCount = reader->getTextureMapCount();
    const auto textureMapTypeCount = reader->getTextureMapTypeCount();

    for (std::uint16_t i = 0; i < textureMapCount; ++i) {
        const auto mapTypeIndex = reader->getTextureMapTypeIndex(i);
        if (mapTypeIndex >= textureMapTypeCount) {
            status.set(TextureMapTypeIndexOORError, i, mapTypeIndex, textureMapTypeCount);
            return false;
        }
    }
    return true;
}

bool verifyTwistData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto twistCount = reader->getTwistCount();

    for (std::uint16_t i = 0; i < twistCount; ++i) {
        const auto& inputIndices = reader->getTwistInputJointIndices(i);
        const auto& outputIndices = reader->getTwistOutputJointIndices(i);
        for (std::uint16_t ii = 0; ii < inputIndices.size(); ++ii) {
            if (inputIndices[ii] >= jointCount) {
                status.set(TwistInputJointOORError, i, inputIndices[ii], jointCount);
                return false;
            }
        }
        for (std::uint16_t ii = 0; ii < outputIndices.size(); ++ii) {
            if (outputIndices[ii] >= jointCount) {
                status.set(TwistOutputJointOORError, i, outputIndices[ii], jointCount);
                return false;
            }
        }
    }
    return true;
}

bool verifySwingData(const rdf::RigDefinitionReader* reader) {
    const auto jointCount = reader->getJointCount();
    const auto swingCount = reader->getSwingCount();

    for (std::uint16_t i = 0; i < swingCount; ++i) {
        const auto& inputIndices = reader->getSwingInputJointIndices(i);
        const auto& outputIndices = reader->getSwingOutputJointIndices(i);
        for (std::uint16_t ii = 0; ii < inputIndices.size(); ++ii) {
            if (inputIndices[ii] >= jointCount) {
                status.set(SwingInputJointOORError, i, inputIndices[ii], jointCount);
                return false;
            }
        }
        for (std::uint16_t ii = 0; ii < outputIndices.size(); ++ii) {
            if (outputIndices[ii] >= jointCount) {
                status.set(SwingOutputJointOORError, i, outputIndices[ii], jointCount);
                return false;
            }
        }
    }
    return true;
}

void validate(const RigDefinitionReader* reader) {
    UnorderedMap<std::uint16_t, std::uint16_t> phaseFunctionToExpressionMap;
    if (!verifyAnimatedMapData(reader))
        return;
    if (!verifyControlData(reader))
        return;
    if (!verifyExpressionData(reader, phaseFunctionToExpressionMap))
        return;
    if (!verifyFunctionData(reader, phaseFunctionToExpressionMap))
        return;
    if (!verifyJointGroupData(reader))
        return;
    if (!verifyJointData(reader))
        return;
    if (!verifyLODData(reader))
        return;
    if (!verifyMeshData(reader))
        return;
    if (!verifyMixRegionData(reader))
        return;
    if (!verifyPSDDefinitionData(reader))
        return;
    if (!verifyPSDControlData(reader))
        return;
    if (!verifyPSDNetData(reader))
        return;
    if (!verifyRBFData(reader))
        return;
    if (!verifyRegionData(reader))
        return;
    if (!verifyShaderData(reader))
        return;
    if (!verifySkinTransferData(reader))
        return;
    if (!verifySplitJointsData(reader))
        return;
    if (!verifySplitMapData(reader))
        return;
    if (!verifySymmetryJointsData(reader))
        return;
    if (!verifySymmetryMeshData(reader))
        return;
    if (!verifyTextureMapData(reader))
        return;
    if (!verifyTwistData(reader))
        return;
    if (!verifySwingData(reader))
        return;
    if (!verifyExpressionJointData(reader))
        return;
}

}  // namespace rdf
