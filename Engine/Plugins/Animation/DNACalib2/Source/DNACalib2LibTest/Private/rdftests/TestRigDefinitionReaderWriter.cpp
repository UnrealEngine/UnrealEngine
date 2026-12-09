// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(RigDefinitionReaderWriterTest, TReaderWriterPairs, );

namespace rdf {

namespace tests {

#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wexit-time-destructors"
#endif
const rdf::TranslationUnit translationUnit{rdf::TranslationUnit::cm};
const rdf::RotationUnit rotationUnit{rdf::RotationUnit::degrees};
const rdf::CoordinateSystem coordinateSystem{rdf::Direction::left, rdf::Direction::up, rdf::Direction::front};
const char* dbComplexity = "A1";
const char* dbName = "MH";

const std::uint16_t guiControlIndex = 10U;
const char* guiControlName = "gui_ctrl_11";
const float guiFromVal = -1.0f;
const float guiToVal = 1.0f;

const std::uint16_t controlIndex = 2U;
const char* controlName = "raw_ctrl_3";
rdf::ControlType controlType = rdf::ControlType::Raw;
const bool controlExportedToRig = true;
const float controlFromVal = 0.0f;
const float controlToVal = 1.0f;

const std::uint16_t guiToRawMappingIndex = 5U;
const float guiToRawSlope = 1.0f;
const float guiToRawCut = 0.0f;

const std::uint16_t jointGroupIndex = 1U;
const char* jointGroupName = "joint_group_3";
const std::vector<std::uint16_t> joints{4U, 0U, 7U};

const std::uint16_t textureMapIndex = 3U;
const char* textureMapName = "map_4";
const std::uint16_t textureMapTypeIndex = 2U;
const bool textureMapBase = true;

const std::uint16_t shaderParamIndex1 = 8U;
const std::uint16_t shaderParamIndex2 = 9U;
const char* shaderParamName1 = "shader_param_9";
const char* shaderParamName2 = "shader_param_10";
const float shaderParamValue1 = 0.123f;
const float shaderParamValue2 = 5.55f;

const std::uint16_t shaderInputIndex1 = 3U;
const std::uint16_t shaderInputIndex2 = 8U;
const char* shaderInputName1 = "shader_input_4";
const char* shaderInputName2 = "shader_input_9";
const std::uint16_t shaderInputTextureMapTypeIndex1 = 4U;
const std::uint16_t shaderInputTextureMapTypeIndex2 = 9U;

const std::uint16_t shaderIndex = 7U;
const char* shaderName = "shader_8";
const rdf::ShaderType shaderType = rdf::ShaderType::DX11;
const std::vector<std::uint16_t> shaderParamIndices{8U, 9U};
const std::vector<std::uint16_t> shaderInputIndices{3U, 8U};

const std::uint16_t meshIndex = 13U;
const char* meshName = "mesh_14";
const bool meshExportedToRig = false;
const std::uint32_t meshVertexCount = 12345U;
const std::uint32_t meshUVCount = 12500U;
const std::uint32_t meshFaceCount = 2U;
const std::vector<std::vector<std::uint32_t>> mesh13FaceVertexIndices = {
    {0U, 1U, 3U, 4U},  // Face-0
    {2U, 5U, 6U, 7U}   // Face-1
};
const std::uint16_t meshMaxInfluencePerVtx = 8U;
const std::uint32_t meshBlendShapeChannelCount = 123U;

const std::uint16_t animatedMapIndex = 1U;
const std::vector<std::uint16_t> animatedMapTextureMaskIndices{0U, 1U, 2U};

const std::uint16_t expressionIndex1 = 10U;
const std::uint16_t expressionIndex2 = 2U;
const std::uint16_t expressionIndex3 = 5U;

const char* expressionName1 = "expression_11";
const char* expressionName2 = "expression_3";
const char* expressionName3 = "expression_6";

const rdf::ExpressionType type1{rdf::ExpressionType::Split};
const rdf::ExpressionType type2{rdf::ExpressionType::Target};

const std::vector<std::uint16_t> meshes1{0U, 1U, 2U};
const std::vector<std::uint16_t> meshes2{0U};
const std::vector<std::uint16_t> meshes3{2U, 0U};

const rdf::ExpressionFunctionType functionType1{rdf::ExpressionFunctionType::Split};
const rdf::ExpressionFunctionType functionType2{rdf::ExpressionFunctionType::Subtract};
const rdf::ExpressionFunctionType functionType3{rdf::ExpressionFunctionType::Sum};

const std::vector<rdf::DeformationType> deformationTypes1{rdf::DeformationType::BlendShapesOnly,
                                                          rdf::DeformationType::JointsOnly,
                                                          rdf::DeformationType::JointsAndBlendShapes};
const std::vector<rdf::DeformationType> deformationTypes2{rdf::DeformationType::BlendShapesOnly};
const std::vector<rdf::DeformationType> deformationTypes3{rdf::DeformationType::JointsAndBlendShapes,
                                                          rdf::DeformationType::BlendShapesOnly};

const std::uint16_t function1 = 6U;
const std::uint16_t function2 = 1U;
const std::uint16_t function3 = 4U;

const std::uint16_t sourceExpression = 7U;
const std::vector<std::uint16_t> splitJoints{5U, 1U};
const std::vector<std::uint16_t> splitMaps{2U};

const std::uint16_t subtrahendExpression = 1U;
const std::uint16_t minuendExpression = 0U;
const float subtrahendMultiplier = 0.4f;
const float minuendMultiplier = 1.0f;

const std::vector<std::uint16_t> expressions{6U, 8U};
const std::vector<float> multipliers{1.0f, 0.5f};

const std::uint16_t splitJointsIndex = 1U;
const float multiplier = 1.0f;
const float rotationX = 1.0f;
const float rotationY = 0.0f;
const float rotationZ = 0.5f;

const std::uint16_t splitMapIndex = 2U;
const char* splitMapName = "split_map_3";
const std::vector<float> weights{0.0f, 1.0f, 1.0f, 0.5f, 0.4f, 1.0f, 0.0f};

const std::uint16_t psdDefinitionIndex = 2U;
const char* psdDefinitionName = "psd_def_3";
const std::uint16_t psdDefinitionLayer = 1U;
const std::uint16_t psdDefinitionCmxExpIndex = 2U;
const std::uint16_t psdDefinitionCorExpIndex = 4U;
const std::uint16_t psdDefinitionTgtExpIndex = 3U;

const std::uint16_t psdNetIndex = 3U;
const char* psdNetName = "psd_net_4";
const std::vector<std::uint16_t> psdNetInputIndices{1U, 2U};
const std::uint16_t psdNetOutputIndex = 1U;
const std::uint16_t psdNetPSDDefIndex = 4U;
const std::vector<float> psdNetValues{1.0f, 1.0f};

const std::uint16_t lodIndex = 3U;
const std::vector<std::uint16_t> lodPSDNetIndices{1U, 2U};
const std::vector<std::uint16_t> lodJointIndices{3U, 4U};
const std::vector<std::uint16_t> lodBSIndices{5U, 6U, 7U};
const std::vector<std::uint16_t> lodAnimMapIndices{8U};
const std::vector<std::uint16_t> lodMeshIndices{9U, 10U};

const std::uint16_t mixRegionIndex = 20U;
const char* mixRegionName = "mix_21";
const std::vector<std::uint16_t> mixRegionJointIndices{4U, 5U, 6U};
const std::vector<float> mixRegionJointWeights{1.0f, 1.0f, 0.5f};
const std::vector<std::uint16_t> mixRegionSplitMapIndices{0U, 1U};

const std::vector<std::uint16_t> symmetryJointMaping{1U, 0U, 0U};
const std::vector<rdf::SymmetrySide> symmetryJointSide{rdf::SymmetrySide::Left,
                                                       rdf::SymmetrySide::Right,
                                                       rdf::SymmetrySide::Center};
const std::uint16_t symmetryMeshIndex = 0U;
const std::vector<std::uint32_t> symmetryMeshVertexMaping{1U, 0U};
const std::vector<rdf::SymmetrySide> symmetryMeshVertexSide{rdf::SymmetrySide::Left, rdf::SymmetrySide::Right};

const std::uint16_t rbfSolverIndex = 0U;
const char* rbfSolverName = "Solver_1";
const rdf::RBFSolverType rbfSolverType = rdf::RBFSolverType::Interpolative;
const rdf::RBFDistanceMethod rbfDistanceMethod = rdf::RBFDistanceMethod::Quaternion;
const rdf::RBFFunctionType rbfFunctionType = rdf::RBFFunctionType::Linear;
const std::vector<std::uint16_t> rbfSolverInputJointIndices{1U, 2U, 3U};
const std::vector<rdf::JointAttributeType> rbfSolverInputJointAttrs{rdf::JointAttributeType::Rotation,
                                                                    rdf::JointAttributeType::Translation,
                                                                    rdf::JointAttributeType::Rotation};
const std::vector<rdf::JointAttributeRepresentation> rbfSolverInputJointAttrReprs{rdf::JointAttributeRepresentation::Quaternion,
                                                                                  rdf::JointAttributeRepresentation::Vector,
                                                                                  rdf::JointAttributeRepresentation::Quaternion};
const std::vector<std::uint16_t> rbfSolverOutputPoseIndices{2U, 3U, 4U};

const std::uint16_t rbfPoseIndex = 0U;
const char* rbfPoseName = "Pose_1";
const std::vector<std::uint16_t> rbfPoseInputRawCtrlIndices{1U, 2U, 3U};
const std::vector<std::uint16_t> rbfPoseOutputExprIndices{4U, 5U, 6U};

const std::uint16_t twistIndex = 0U;
const std::vector<std::uint16_t> twistInputJointIndices{1U, 2U, 3U};
const std::vector<std::uint16_t> twistOutputJointIndices{2U, 3U, 4U};

const std::uint16_t swingIndex = 0U;
const std::vector<std::uint16_t> swingInputJointIndices{1U, 2U, 3U};
const std::vector<std::uint16_t> swingOutputJointIndices{2U, 3U, 4U};

const std::uint16_t skinTransferIndex = 0U;
const std::uint16_t skinTransferMappingIndex = 0U;
const std::uint16_t skinTransferGeometryMeshIndex = 2U;
const std::uint16_t skinTransferTargetMeshIndex = 3U;
const std::uint16_t skinTransferSourceMeshIndex = 3U;
const std::uint16_t skinTransferTargetJointIndex = 3U;
const std::vector<std::uint16_t> skinTransferSourceJointIndices{8U, 9U};

#ifdef __clang__
    #pragma clang diagnostic pop
#endif

}  // namespace tests

}  // namespace rdf

static void initRDFWriter(rdf::RigDefinitionWriter* writer) {
    using namespace rdf::tests;

    writer->setTranslationUnit(translationUnit);
    writer->setRotationUnit(rotationUnit);
    writer->setCoordinateSystem(coordinateSystem);
    writer->setDBComplexity(dbComplexity);
    writer->setDBName(dbName);

    writer->setGUIControlName(guiControlIndex, guiControlName);
    writer->setGUIControlFromValue(guiControlIndex, guiFromVal);
    writer->setGUIControlToValue(guiControlIndex, guiToVal);

    writer->setControlName(controlIndex, controlName);
    writer->setControlType(controlIndex, controlType);
    writer->setControlExportedToRig(controlIndex, controlExportedToRig);
    writer->setControlFromValue(controlIndex, controlFromVal);
    writer->setControlToValue(controlIndex, controlToVal);

    writer->setGUIToRawInputIndex(guiToRawMappingIndex, guiControlIndex);
    writer->setGUIToRawOutputIndex(guiToRawMappingIndex, controlIndex);
    writer->setGUIToRawFromValue(guiToRawMappingIndex, controlFromVal);
    writer->setGUIToRawToValue(guiToRawMappingIndex, controlToVal);
    writer->setGUIToRawSlopeValue(guiToRawMappingIndex, guiToRawSlope);
    writer->setGUIToRawCutValue(guiToRawMappingIndex, guiToRawCut);

    writer->setJointGroupName(jointGroupIndex, jointGroupName);
    writer->setJointGroupJointIndices(jointGroupIndex, joints.data(), static_cast<std::uint16_t>(joints.size()));

    writer->setTextureMapName(textureMapIndex, textureMapName);
    writer->setTextureMapTypeIndex(textureMapIndex, textureMapTypeIndex);
    writer->setTextureMapBase(textureMapIndex, textureMapBase);

    writer->setShaderParameterName(shaderParamIndex1, shaderParamName1);
    writer->setShaderParameterName(shaderParamIndex2, shaderParamName2);
    writer->setShaderParameterValue(shaderParamIndex1, shaderParamValue1);
    writer->setShaderParameterValue(shaderParamIndex2, shaderParamValue2);

    writer->setShaderInputName(shaderInputIndex1, shaderInputName1);
    writer->setShaderInputName(shaderInputIndex2, shaderInputName2);
    writer->setShaderInputTextureMapTypeIndex(shaderInputIndex1, shaderInputTextureMapTypeIndex1);
    writer->setShaderInputTextureMapTypeIndex(shaderInputIndex2, shaderInputTextureMapTypeIndex2);

    writer->setShaderName(shaderIndex, shaderName);
    writer->setShaderType(shaderIndex, shaderType);
    writer->setShaderParameterIndices(shaderIndex,
                                      shaderParamIndices.data(),
                                      static_cast<std::uint16_t>(shaderParamIndices.size()));
    writer->setShaderInputIndices(shaderIndex, shaderInputIndices.data(), static_cast<std::uint16_t>(shaderInputIndices.size()));

    writer->setMeshName(meshIndex, meshName);
    writer->setMeshShaderIndex(meshIndex, shaderIndex);
    writer->setMeshExportedToRig(meshIndex, meshExportedToRig);
    writer->setMeshVertexCount(meshIndex, meshVertexCount);
    writer->setMeshUVCount(meshIndex, meshUVCount);
    writer->setMeshFaceCount(meshIndex, meshFaceCount);
    for (std::uint32_t faceIndex = {}; faceIndex < meshFaceCount; ++faceIndex) {
        writer->setMeshFaceVertexIndices(meshIndex,
                                         faceIndex,
                                         mesh13FaceVertexIndices[faceIndex].data(),
                                         static_cast<std::uint32_t>(mesh13FaceVertexIndices[faceIndex].size()));
    }
    writer->setMeshMaximumInfluencePerVertex(meshIndex, meshMaxInfluencePerVtx);
    writer->setMeshBlendShapeChannelCount(meshIndex, meshBlendShapeChannelCount);

    writer->setAnimatedMapTextureMapIndex(animatedMapIndex, textureMapIndex);
    writer->setAnimatedMapTextureMaskIndices(animatedMapIndex,
                                             animatedMapTextureMaskIndices.data(),
                                             static_cast<std::uint16_t>(animatedMapTextureMaskIndices.size()));

    writer->setExpressionName(expressionIndex1, expressionName1);
    writer->setExpressionName(expressionIndex2, expressionName2);
    writer->setExpressionName(expressionIndex3, expressionName3);

    writer->setExpressionType(expressionIndex1, type1);
    writer->setExpressionType(expressionIndex2, type2);
    writer->setExpressionType(expressionIndex3, type2);

    writer->setExpressionMeshIndices(expressionIndex1, meshes1.data(), static_cast<std::uint16_t>(meshes1.size()));
    writer->setExpressionMeshIndices(expressionIndex2, meshes2.data(), static_cast<std::uint16_t>(meshes2.size()));
    writer->setExpressionMeshIndices(expressionIndex3, meshes3.data(), static_cast<std::uint16_t>(meshes3.size()));

    writer->setExpressionFunctionType(expressionIndex1, functionType1);
    writer->setExpressionFunctionType(expressionIndex2, functionType2);
    writer->setExpressionFunctionType(expressionIndex3, functionType3);

    writer->setExpressionMeshDeformationTypes(expressionIndex1,
                                              deformationTypes1.data(),
                                              static_cast<std::uint16_t>(deformationTypes1.size()));
    writer->setExpressionMeshDeformationTypes(expressionIndex2,
                                              deformationTypes2.data(),
                                              static_cast<std::uint16_t>(deformationTypes2.size()));
    writer->setExpressionMeshDeformationTypes(expressionIndex3,
                                              deformationTypes3.data(),
                                              static_cast<std::uint16_t>(deformationTypes3.size()));

    writer->setExpressionFunctionIndex(expressionIndex1, function1);
    writer->setExpressionFunctionIndex(expressionIndex2, function2);
    writer->setExpressionFunctionIndex(expressionIndex3, function3);

    writer->setSplitExpressionFunctionSourceExpressionIndex(function1, sourceExpression);
    writer->setSplitExpressionFunctionSplitJointsIndices(function1,
                                                         splitJoints.data(),
                                                         static_cast<std::uint16_t>(splitJoints.size()));
    writer->setSplitExpressionFunctionSplitMapIndices(function1, splitMaps.data(), static_cast<std::uint16_t>(splitMaps.size()));

    writer->setSubtractExpressionFunctionSubtrahendExpressionIndex(function2, subtrahendExpression);
    writer->setSubtractExpressionFunctionMinuendExpressionIndex(function2, minuendExpression);
    writer->setSubtractExpressionFunctionSubtrahendMultiplier(function2, subtrahendMultiplier);
    writer->setSubtractExpressionFunctionMinuendMultiplier(function2, minuendMultiplier);

    writer->setSumExpressionFunctionExpressionIndices(function3,
                                                      expressions.data(),
                                                      static_cast<std::uint16_t>(expressions.size()));
    writer->setSumExpressionFunctionMultipliers(function3, multipliers.data(), static_cast<std::uint16_t>(multipliers.size()));

    writer->setSplitJointsJointGroupIndex(splitJointsIndex, jointGroupIndex);
    writer->setSplitJointsMultiplier(splitJointsIndex, multiplier);
    writer->setSplitJointsRotation(splitJointsIndex, {rotationX, rotationY, rotationZ});

    writer->setSplitMapName(splitMapIndex, splitMapName);
    writer->setSplitMapMeshIndex(splitMapIndex, meshIndex);
    writer->setSplitMapWeights(splitMapIndex, weights.data(), static_cast<std::uint32_t>(weights.size()));

    writer->setPSDDefinitionName(psdDefinitionIndex, psdDefinitionName);
    writer->setPSDDefinitionLayer(psdDefinitionIndex, psdDefinitionLayer);
    writer->setPSDDefinitionComplexExpressionIndex(psdDefinitionIndex, psdDefinitionCmxExpIndex);
    writer->setPSDDefinitionTargetExpressionIndex(psdDefinitionIndex, psdDefinitionTgtExpIndex);
    writer->setPSDDefinitionCorrectiveExpressionIndex(psdDefinitionIndex, psdDefinitionCorExpIndex);

    writer->setPSDNetName(psdNetIndex, psdNetName);
    writer->setPSDNetInputExpressionIndices(psdNetIndex,
                                            psdNetInputIndices.data(),
                                            static_cast<std::uint16_t>(psdNetInputIndices.size()));
    writer->setPSDNetOutputExpressionIndex(psdNetIndex, psdNetOutputIndex);
    writer->setPSDNetValues(psdNetIndex, psdNetValues.data(), static_cast<std::uint16_t>(psdNetValues.size()));
    writer->setPSDNetPSDDefinitionIndex(psdNetIndex, psdNetPSDDefIndex);

    writer->setLODPSDNetIndices(lodIndex, lodPSDNetIndices.data(), static_cast<std::uint16_t>(lodPSDNetIndices.size()));
    writer->setLODJointIndices(lodIndex, lodJointIndices.data(), static_cast<std::uint16_t>(lodJointIndices.size()));
    writer->setLODBlendShapeChannelIndices(lodIndex, lodBSIndices.data(), static_cast<std::uint16_t>(lodBSIndices.size()));
    writer->setLODAnimatedMapChannelIndices(lodIndex,
                                            lodAnimMapIndices.data(),
                                            static_cast<std::uint16_t>(lodAnimMapIndices.size()));
    writer->setLODMeshIndices(lodIndex, lodMeshIndices.data(), static_cast<std::uint16_t>(lodMeshIndices.size()));

    writer->setMixRegionName(mixRegionIndex, mixRegionName);
    writer->setMixRegionJointIndices(mixRegionIndex,
                                     mixRegionJointIndices.data(),
                                     static_cast<std::uint16_t>(mixRegionJointIndices.size()));
    writer->setMixRegionJointWeights(mixRegionIndex,
                                     mixRegionJointWeights.data(),
                                     static_cast<std::uint16_t>(mixRegionJointWeights.size()));
    writer->setMixRegionSplitMapIndices(mixRegionIndex,
                                        mixRegionSplitMapIndices.data(),
                                        static_cast<std::uint16_t>(mixRegionSplitMapIndices.size()));

    writer->setSymmetryJointMappings(symmetryJointMaping.data(), static_cast<std::uint16_t>(symmetryJointMaping.size()));
    writer->setSymmetryJointSides(symmetryJointSide.data(), static_cast<std::uint16_t>(symmetryJointSide.size()));
    writer->setSymmetryMeshMeshIndex(symmetryMeshIndex, meshIndex);
    writer->setSymmetryMeshVertexMappings(symmetryMeshIndex,
                                          symmetryMeshVertexMaping.data(),
                                          static_cast<std::uint32_t>(symmetryMeshVertexMaping.size()));
    writer->setSymmetryMeshVertexSides(symmetryMeshIndex,
                                       symmetryMeshVertexSide.data(),
                                       static_cast<std::uint32_t>(symmetryMeshVertexSide.size()));

    writer->setRBFSolverName(rbfSolverIndex, rbfSolverName);
    writer->setRBFSolverType(rbfSolverIndex, rbfSolverType);
    writer->setRBFSolverDistanceMethod(rbfSolverIndex, rbfDistanceMethod);
    writer->setRBFSolverFunctionType(rbfSolverIndex, rbfFunctionType);
    writer->setRBFSolverInputJointIndices(rbfSolverIndex,
                                          rbfSolverInputJointIndices.data(),
                                          static_cast<std::uint16_t>(rbfSolverInputJointIndices.size()));
    writer->setRBFSolverInputJointAttributes(rbfSolverIndex,
                                             rbfSolverInputJointAttrs.data(),
                                             static_cast<std::uint16_t>(rbfSolverInputJointAttrs.size()));
    writer->setRBFSolverInputJointAttributeRepresentations(rbfSolverIndex,
                                                           rbfSolverInputJointAttrReprs.data(),
                                                           static_cast<std::uint16_t>(rbfSolverInputJointAttrReprs.size()));
    writer->setRBFSolverOutputPoseIndices(rbfSolverIndex,
                                          rbfSolverOutputPoseIndices.data(),
                                          static_cast<std::uint16_t>(rbfSolverOutputPoseIndices.size()));

    writer->setRBFPoseName(rbfPoseIndex, rbfPoseName);
    writer->setRBFPoseInputRawControlIndices(rbfPoseIndex,
                                             rbfPoseInputRawCtrlIndices.data(),
                                             static_cast<std::uint16_t>(rbfPoseInputRawCtrlIndices.size()));
    writer->setRBFPoseOutputExpressionIndices(rbfPoseIndex,
                                              rbfPoseOutputExprIndices.data(),
                                              static_cast<std::uint16_t>(rbfPoseOutputExprIndices.size()));

    writer->setTwistInputJointIndices(twistIndex,
                                      twistInputJointIndices.data(),
                                      static_cast<std::uint16_t>(twistInputJointIndices.size()));
    writer->setTwistOutputJointIndices(twistIndex,
                                       twistOutputJointIndices.data(),
                                       static_cast<std::uint16_t>(twistOutputJointIndices.size()));

    writer->setSwingInputJointIndices(swingIndex,
                                      swingInputJointIndices.data(),
                                      static_cast<std::uint16_t>(swingInputJointIndices.size()));
    writer->setSwingOutputJointIndices(swingIndex,
                                       swingOutputJointIndices.data(),
                                       static_cast<std::uint16_t>(swingOutputJointIndices.size()));

    writer->setSkinTransferGeometryMeshIndex(skinTransferIndex, skinTransferGeometryMeshIndex);
    writer->setSkinTransferTargetMeshIndex(skinTransferIndex, skinTransferTargetMeshIndex);
    writer->setSkinTransferSourceMeshIndex(skinTransferIndex, skinTransferSourceMeshIndex);
    writer->setSkinTransferTargetJointIndex(skinTransferIndex, skinTransferMappingIndex, skinTransferTargetJointIndex);
    writer->setSkinTransferSourceJointIndices(skinTransferIndex,
                                              skinTransferMappingIndex,
                                              skinTransferSourceJointIndices.data(),
                                              static_cast<std::uint16_t>(skinTransferSourceJointIndices.size()));
}

static void verifyRDFReader(const rdf::RigDefinitionReader* reader) {
    using namespace rdf::tests;

    ASSERT_EQ(reader->getTranslationUnit(), translationUnit);
    ASSERT_EQ(reader->getRotationUnit(), rotationUnit);
    ASSERT_EQ(reader->getCoordinateSystem().xAxis, coordinateSystem.xAxis);
    ASSERT_EQ(reader->getCoordinateSystem().yAxis, coordinateSystem.yAxis);
    ASSERT_EQ(reader->getCoordinateSystem().zAxis, coordinateSystem.zAxis);
    ASSERT_STREQ(reader->getDBComplexity(), dbComplexity);
    ASSERT_STREQ(reader->getDBName(), dbName);

    ASSERT_STREQ(reader->getGUIControlName(guiControlIndex), guiControlName);
    ASSERT_EQ(reader->getGUIControlFromValue(guiControlIndex), guiFromVal);
    ASSERT_EQ(reader->getGUIControlToValue(guiControlIndex), guiToVal);
    ASSERT_STREQ(reader->getControlName(controlIndex), controlName);
    ASSERT_EQ(reader->getControlType(controlIndex), controlType);
    ASSERT_EQ(reader->getControlExportedToRig(controlIndex), controlExportedToRig);
    ASSERT_EQ(reader->getControlFromValue(controlIndex), controlFromVal);
    ASSERT_EQ(reader->getControlToValue(controlIndex), controlToVal);
    ASSERT_EQ(reader->getGUIToRawInputIndex(guiToRawMappingIndex), guiControlIndex);
    ASSERT_EQ(reader->getGUIToRawOutputIndex(guiToRawMappingIndex), controlIndex);
    ASSERT_EQ(reader->getGUIToRawFromValue(guiToRawMappingIndex), controlFromVal);
    ASSERT_EQ(reader->getGUIToRawToValue(guiToRawMappingIndex), controlToVal);
    ASSERT_EQ(reader->getGUIToRawSlopeValue(guiToRawMappingIndex), guiToRawSlope);
    ASSERT_EQ(reader->getGUIToRawCutValue(guiToRawMappingIndex), guiToRawCut);

    ASSERT_EQ(reader->getJointGroupCount(), jointGroupIndex + 1U);
    ASSERT_STREQ(reader->getJointGroupName(jointGroupIndex), jointGroupName);
    ASSERT_ELEMENTS_EQ(reader->getJointGroupJointIndices(jointGroupIndex), joints, joints.size());

    ASSERT_EQ(reader->getTextureMapCount(), textureMapIndex + 1U);
    ASSERT_STREQ(reader->getTextureMapName(textureMapIndex), textureMapName);
    ASSERT_EQ(reader->getTextureMapTypeIndex(textureMapIndex), textureMapTypeIndex);
    ASSERT_EQ(reader->getTextureMapBase(textureMapIndex), textureMapBase);

    ASSERT_EQ(reader->getShaderParameterCount(), shaderParamIndex2 + 1U);
    ASSERT_STREQ(reader->getShaderParameterName(shaderParamIndex1), shaderParamName1);
    ASSERT_STREQ(reader->getShaderParameterName(shaderParamIndex2), shaderParamName2);
    ASSERT_EQ(reader->getShaderParameterValue(shaderParamIndex1), shaderParamValue1);
    ASSERT_EQ(reader->getShaderParameterValue(shaderParamIndex2), shaderParamValue2);

    ASSERT_EQ(reader->getShaderInputCount(), shaderInputIndex2 + 1U);
    ASSERT_STREQ(reader->getShaderInputName(shaderInputIndex1), shaderInputName1);
    ASSERT_STREQ(reader->getShaderInputName(shaderInputIndex2), shaderInputName2);
    ASSERT_EQ(reader->getShaderInputTextureMapTypeIndex(shaderInputIndex1), shaderInputTextureMapTypeIndex1);
    ASSERT_EQ(reader->getShaderInputTextureMapTypeIndex(shaderInputIndex2), shaderInputTextureMapTypeIndex2);

    ASSERT_EQ(reader->getShaderCount(), shaderIndex + 1U);
    ASSERT_STREQ(reader->getShaderName(shaderIndex), shaderName);
    ASSERT_EQ(reader->getShaderType(shaderIndex), shaderType);
    ASSERT_ELEMENTS_EQ(reader->getShaderParameterIndices(shaderIndex), shaderParamIndices, shaderParamIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getShaderInputIndices(shaderIndex), shaderInputIndices, shaderInputIndices.size());

    ASSERT_EQ(reader->getMeshCount(), meshIndex + 1U);
    ASSERT_STREQ(reader->getMeshName(meshIndex), meshName);
    ASSERT_EQ(reader->getMeshShaderIndex(meshIndex), shaderIndex);
    ASSERT_EQ(reader->getMeshExportedToRig(meshIndex), meshExportedToRig);
    ASSERT_EQ(reader->getMeshVertexCount(meshIndex), meshVertexCount);
    ASSERT_EQ(reader->getMeshUVCount(meshIndex), meshUVCount);
    ASSERT_EQ(reader->getMeshFaceCount(meshIndex), meshFaceCount);
    for (std::uint32_t faceIndex = {}; faceIndex < meshFaceCount; ++faceIndex) {
        ASSERT_EQ(reader->getMeshFaceVertexIndices(meshIndex, faceIndex), mesh13FaceVertexIndices[faceIndex]);
    }

    ASSERT_EQ(reader->getMeshMaximumInfluencePerVertex(meshIndex), meshMaxInfluencePerVtx);
    ASSERT_EQ(reader->getMeshBlendShapeChannelCount(meshIndex), meshBlendShapeChannelCount);

    ASSERT_EQ(reader->getAnimatedMapCount(), animatedMapIndex + 1U);
    ASSERT_EQ(reader->getAnimatedMapTextureMapIndex(animatedMapIndex), textureMapIndex);
    ASSERT_ELEMENTS_EQ(reader->getAnimatedMapTextureMaskIndices(animatedMapIndex),
                       animatedMapTextureMaskIndices,
                       animatedMapTextureMaskIndices.size());

    ASSERT_STREQ(reader->getExpressionName(expressionIndex1), expressionName1);
    ASSERT_STREQ(reader->getExpressionName(expressionIndex2), expressionName2);
    ASSERT_STREQ(reader->getExpressionName(expressionIndex3), expressionName3);

    ASSERT_EQ(reader->getExpressionType(expressionIndex1), type1);
    ASSERT_EQ(reader->getExpressionType(expressionIndex2), type2);
    ASSERT_EQ(reader->getExpressionType(expressionIndex3), type2);
    ASSERT_EQ(reader->getExpressionType(4U), rdf::ExpressionType::Unspecified);

    ASSERT_EQ(reader->getExpressionFunctionType(expressionIndex1), functionType1);
    ASSERT_EQ(reader->getExpressionFunctionType(expressionIndex2), functionType2);
    ASSERT_EQ(reader->getExpressionFunctionType(expressionIndex3), functionType3);
    ASSERT_EQ(reader->getExpressionFunctionType(4U), rdf::ExpressionFunctionType::Unspecified);

    ASSERT_EQ(reader->getExpressionFunctionIndex(expressionIndex1), function1);
    ASSERT_EQ(reader->getExpressionFunctionIndex(expressionIndex2), function2);
    ASSERT_EQ(reader->getExpressionFunctionIndex(expressionIndex3), function3);
    ASSERT_EQ(reader->getExpressionFunctionIndex(4U), {});

    ASSERT_ELEMENTS_EQ(reader->getExpressionMeshIndices(expressionIndex1), meshes1, meshes1.size());
    ASSERT_ELEMENTS_EQ(reader->getExpressionMeshIndices(expressionIndex2), meshes2, meshes2.size());
    ASSERT_ELEMENTS_EQ(reader->getExpressionMeshIndices(expressionIndex3), meshes3, meshes3.size());

    ASSERT_ELEMENTS_EQ(reader->getExpressionMeshDeformationTypes(expressionIndex1), deformationTypes1, deformationTypes1.size());
    ASSERT_ELEMENTS_EQ(reader->getExpressionMeshDeformationTypes(expressionIndex2), deformationTypes2, deformationTypes2.size());
    ASSERT_ELEMENTS_EQ(reader->getExpressionMeshDeformationTypes(expressionIndex3), deformationTypes3, deformationTypes3.size());

    ASSERT_EQ(reader->getExpressionCount(), 11U);

    ASSERT_EQ(reader->getSplitExpressionFunctionCount(), function1 + 1U);
    ASSERT_EQ(reader->getSplitExpressionFunctionSourceExpressionIndex(function1), sourceExpression);
    ASSERT_ELEMENTS_EQ(reader->getSplitExpressionFunctionSplitJointsIndices(function1), splitJoints, splitJoints.size());
    ASSERT_ELEMENTS_EQ(reader->getSplitExpressionFunctionSplitMapIndices(function1), splitMaps, splitMaps.size());

    ASSERT_EQ(reader->getSubtractExpressionFunctionCount(), function2 + 1U);
    ASSERT_EQ(reader->getSubtractExpressionFunctionSubtrahendExpressionIndex(function2), subtrahendExpression);
    ASSERT_EQ(reader->getSubtractExpressionFunctionMinuendExpressionIndex(function2), minuendExpression);
    ASSERT_EQ(reader->getSubtractExpressionFunctionSubtrahendMultiplier(function2), subtrahendMultiplier);
    ASSERT_EQ(reader->getSubtractExpressionFunctionMinuendMultiplier(function2), minuendMultiplier);

    ASSERT_EQ(reader->getSumExpressionFunctionCount(), function3 + 1U);
    ASSERT_ELEMENTS_EQ(reader->getSumExpressionFunctionExpressionIndices(function3), expressions, expressions.size());
    ASSERT_ELEMENTS_EQ(reader->getSumExpressionFunctionMultipliers(function3), multipliers, multipliers.size());

    ASSERT_EQ(reader->getSplitJointsCount(), splitJointsIndex + 1U);
    ASSERT_EQ(reader->getSplitJointsJointGroupIndex(splitJointsIndex), jointGroupIndex);
    ASSERT_EQ(reader->getSplitJointsMultiplier(splitJointsIndex), multiplier);
    ASSERT_EQ(reader->getSplitJointsRotation(splitJointsIndex), (rdf::Vector3{rotationX, rotationY, rotationZ}));

    ASSERT_EQ(reader->getSplitMapCount(), splitMapIndex + 1U);
    ASSERT_STREQ(reader->getSplitMapName(splitMapIndex), splitMapName);
    ASSERT_EQ(reader->getSplitMapMeshIndex(splitMapIndex), meshIndex);
    ASSERT_ELEMENTS_EQ(reader->getSplitMapWeights(splitMapIndex), weights, weights.size());

    ASSERT_EQ(reader->getPSDDefinitionCount(), psdDefinitionIndex + 1U);
    ASSERT_STREQ(reader->getPSDDefinitionName(psdDefinitionIndex), psdDefinitionName);
    ASSERT_EQ(reader->getPSDDefinitionLayer(psdDefinitionIndex), psdDefinitionLayer);
    ASSERT_EQ(reader->getPSDDefinitionComplexExpressionIndex(psdDefinitionIndex), psdDefinitionCmxExpIndex);
    ASSERT_EQ(reader->getPSDDefinitionTargetExpressionIndex(psdDefinitionIndex), psdDefinitionTgtExpIndex);
    ASSERT_EQ(reader->getPSDDefinitionCorrectiveExpressionIndex(psdDefinitionIndex), psdDefinitionCorExpIndex);

    ASSERT_EQ(reader->getPSDNetCount(), psdNetIndex + 1U);
    ASSERT_STREQ(reader->getPSDNetName(psdNetIndex), psdNetName);
    ASSERT_ELEMENTS_EQ(reader->getPSDNetInputExpressionIndices(psdNetIndex), psdNetInputIndices, psdNetInputIndices.size());
    ASSERT_EQ(reader->getPSDNetOutputExpressionIndex(psdNetIndex), psdNetOutputIndex);
    ASSERT_ELEMENTS_EQ(reader->getPSDNetValues(psdNetIndex), psdNetValues, psdNetValues.size());
    ASSERT_EQ(reader->getPSDNetPSDDefinitionIndex(psdNetIndex), psdNetPSDDefIndex);

    ASSERT_EQ(reader->getLODCount(), lodIndex + 1U);
    ASSERT_ELEMENTS_EQ(reader->getLODPSDNetIndices(lodIndex), lodPSDNetIndices, lodPSDNetIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getLODJointIndices(lodIndex), lodJointIndices, lodJointIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getLODBlendShapeChannelIndices(lodIndex), lodBSIndices, lodBSIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getLODAnimatedMapChannelIndices(lodIndex), lodAnimMapIndices, lodAnimMapIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getLODMeshIndices(lodIndex), lodMeshIndices, lodMeshIndices.size());

    ASSERT_EQ(reader->getMixRegionCount(), mixRegionIndex + 1U);
    ASSERT_STREQ(reader->getMixRegionName(mixRegionIndex), mixRegionName);
    ASSERT_ELEMENTS_EQ(reader->getMixRegionJointIndices(mixRegionIndex), mixRegionJointIndices, mixRegionJointIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getMixRegionJointWeights(mixRegionIndex), mixRegionJointWeights, mixRegionJointWeights.size());
    ASSERT_ELEMENTS_EQ(reader->getMixRegionSplitMapIndices(mixRegionIndex),
                       mixRegionSplitMapIndices,
                       mixRegionSplitMapIndices.size());

    ASSERT_ELEMENTS_EQ(reader->getSymmetryJointMappings(), symmetryJointMaping, symmetryJointMaping.size());
    ASSERT_ELEMENTS_EQ(reader->getSymmetryJointSides(), symmetryJointSide, symmetryJointSide.size());
    ASSERT_EQ(reader->getSymmetryMeshCount(), symmetryMeshIndex + 1U);
    ASSERT_EQ(reader->getSymmetryMeshMeshIndex(symmetryMeshIndex), meshIndex);
    ASSERT_ELEMENTS_EQ(reader->getSymmetryMeshVertexMappings(symmetryMeshIndex),
                       symmetryMeshVertexMaping,
                       symmetryMeshVertexMaping.size());
    ASSERT_ELEMENTS_EQ(reader->getSymmetryMeshVertexSides(symmetryMeshIndex),
                       symmetryMeshVertexSide,
                       symmetryMeshVertexSide.size());

    ASSERT_EQ(rbfSolverIndex + 1U, reader->getRBFSolverCount());
    ASSERT_STREQ(reader->getRBFSolverName(rbfSolverIndex), rbfSolverName);
    ASSERT_EQ(reader->getRBFSolverType(rbfSolverIndex), rbfSolverType);
    ASSERT_EQ(reader->getRBFSolverDistanceMethod(rbfSolverIndex), rbfDistanceMethod);
    ASSERT_EQ(reader->getRBFSolverFunctionType(rbfSolverIndex), rbfFunctionType);
    ASSERT_ELEMENTS_EQ(reader->getRBFSolverInputJointIndices(rbfSolverIndex),
                       rbfSolverInputJointIndices,
                       rbfSolverInputJointIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getRBFSolverInputJointAttributes(rbfSolverIndex),
                       rbfSolverInputJointAttrs,
                       rbfSolverInputJointAttrs.size());
    ASSERT_ELEMENTS_EQ(reader->getRBFSolverInputJointAttributeRepresentations(rbfSolverIndex),
                       rbfSolverInputJointAttrReprs,
                       rbfSolverInputJointAttrReprs.size());
    ASSERT_ELEMENTS_EQ(reader->getRBFSolverOutputPoseIndices(rbfSolverIndex),
                       rbfSolverOutputPoseIndices,
                       rbfSolverOutputPoseIndices.size());

    ASSERT_EQ(rbfPoseIndex + 1U, reader->getRBFSolverCount());
    ASSERT_STREQ(reader->getRBFPoseName(rbfPoseIndex), rbfPoseName);
    ASSERT_ELEMENTS_EQ(reader->getRBFPoseInputRawControlIndices(rbfPoseIndex),
                       rbfPoseInputRawCtrlIndices,
                       rbfPoseInputRawCtrlIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getRBFPoseOutputExpressionIndices(rbfPoseIndex),
                       rbfPoseOutputExprIndices,
                       rbfPoseOutputExprIndices.size());

    ASSERT_EQ(twistIndex + 1U, reader->getTwistCount());
    ASSERT_ELEMENTS_EQ(reader->getTwistInputJointIndices(twistIndex), twistInputJointIndices, twistInputJointIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getTwistOutputJointIndices(twistIndex), twistOutputJointIndices, twistOutputJointIndices.size());

    ASSERT_EQ(swingIndex + 1U, reader->getSwingCount());
    ASSERT_ELEMENTS_EQ(reader->getSwingInputJointIndices(swingIndex), swingInputJointIndices, swingInputJointIndices.size());
    ASSERT_ELEMENTS_EQ(reader->getSwingOutputJointIndices(swingIndex), swingOutputJointIndices, swingOutputJointIndices.size());

    ASSERT_EQ(skinTransferIndex + 1U, reader->getSkinTransferCount());
    ASSERT_EQ(reader->getSkinTransferGeometryMeshIndex(skinTransferIndex), skinTransferGeometryMeshIndex);
    ASSERT_EQ(reader->getSkinTransferTargetMeshIndex(skinTransferIndex), skinTransferTargetMeshIndex);
    ASSERT_EQ(reader->getSkinTransferSourceMeshIndex(skinTransferIndex), skinTransferSourceMeshIndex);
    ASSERT_EQ(reader->getSkinTransferTargetJointIndex(skinTransferIndex, skinTransferMappingIndex), skinTransferTargetJointIndex);
    ASSERT_ELEMENTS_EQ(reader->getSkinTransferSourceJointIndices(skinTransferIndex, skinTransferMappingIndex),
                       skinTransferSourceJointIndices,
                       skinTransferSourceJointIndices.size());
}

TYPED_TEST(RigDefinitionReaderWriterTest, ReadWriteTest) {
    initRDFWriter(this->writer.get());

    this->writer->write();
    this->stream->seek(0UL);
    this->reader->read();

    verifyRDFReader(this->reader.get());
}

TYPED_TEST(RigDefinitionReaderWriterTest, CloneTest) {
    initRDFWriter(this->writer.get());

    this->writer->write();
    this->stream->seek(0UL);
    this->reader->read();

    auto cloneStream = pma::makeScoped<trio::MemoryStream>();
    auto cloneWriter = pma::makeScoped<typename TestFixture::TStreamWriter>(cloneStream.get());
    auto cloneReader = pma::makeScoped<typename TestFixture::TStreamReader>(cloneStream.get());

    cloneWriter->setFrom(this->reader.get());
    cloneWriter->write();
    cloneStream->seek(0UL);
    cloneReader->read();

    verifyRDFReader(cloneReader.get());
}
