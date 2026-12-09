// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/types/Aliases.h"

#include <rdf/RigDefinitionReader.h>

#include <cstdint>

#if defined(__clang__) || defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#if defined(_MSC_VER) && !defined(__clang__)
    #pragma warning(push)
    #pragma warning(disable : 4100)
#endif

namespace dnac2 {

using namespace rdf;

class FakeRDFReader : public RigDefinitionReader {
public:
    ~FakeRDFReader();

    void validate() const override {
    }

    // AnimatedMapReader methods
    std::uint16_t getAnimatedMapCount() const override {
        return {};
    }

    std::uint16_t getAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex) const override {
        return {};
    }

    // ControlReader methods
    std::uint16_t getGUIControlCount() const override {
        return {};
    }

    StringView getGUIControlName(std::uint16_t guiControlIndex) const override {
        return {};
    }

    float getGUIControlFromValue(std::uint16_t guiControlIndex) const override {
        return {};
    }

    float getGUIControlToValue(std::uint16_t guiControlIndex) const override {
        return {};
    }

    std::uint16_t getControlCount() const override {
        return {};
    }

    StringView getControlName(std::uint16_t controlIndex) const override {
        return {};
    }

    rdf::ControlType getControlType(std::uint16_t controlIndex) const override {
        return {};
    }

    bool getControlExportedToRig(std::uint16_t controlIndex) const override {
        return {};
    }

    float getControlFromValue(std::uint16_t controlIndex) const override {
        return {};
    }

    float getControlToValue(std::uint16_t controlIndex) const override {
        return {};
    }

    std::uint16_t getGUIToRawCount() const override {
        return {};
    }

    std::uint16_t getGUIToRawInputIndex(std::uint16_t mappingIndex) const override {
        return {};
    }

    std::uint16_t getGUIToRawOutputIndex(std::uint16_t mappingIndex) const override {
        return {};
    }

    float getGUIToRawFromValue(std::uint16_t mappingIndex) const override {
        return {};
    }

    float getGUIToRawToValue(std::uint16_t mappingIndex) const override {
        return {};
    }

    float getGUIToRawSlopeValue(std::uint16_t mappingIndex) const override {
        return {};
    }

    float getGUIToRawCutValue(std::uint16_t mappingIndex) const override {
        return {};
    }

    // DescriptorReader methods
    rdf::TranslationUnit getTranslationUnit() const override {
        return {};
    }

    rdf::RotationUnit getRotationUnit() const override {
        return {};
    }

    rdf::CoordinateSystem getCoordinateSystem() const override {
        return {rdf::Direction::left, rdf::Direction::up, rdf::Direction::front};
    }

    rdf::RotationSequence getRotationSequence() const override {
        return rdf::RotationSequence::xyz;
    }

    rdf::RotationSign getRotationSign() const override {
        return {rdf::RotationDirection::positive, rdf::RotationDirection::positive, rdf::RotationDirection::positive};
    }

    rdf::FaceWindingOrder getFaceWindingOrder() const override {
        return rdf::FaceWindingOrder::ccw;
    }

    StringView getDBComplexity() const override {
        return {};
    }

    StringView getDBName() const override {
        return {};
    }

    // DNAJointGroupReader methods
    std::uint16_t getDNAJointGroupCount() const override {
        return {};
    }

    StringView getDNAJointGroupName(std::uint16_t dnaJointGroupIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getDNAJointGroupJointIndices(std::uint16_t dnaJointGroupIndex) const override {
        return {};
    }

    // ExpressionReader methods
    std::uint16_t getExpressionCount() const override {
        return {};
    }

    StringView getExpressionName(std::uint16_t expressionIndex) const override {
        return {};
    }

    ExpressionType getExpressionType(std::uint16_t expressionIndex) const override {
        return {};
    }

    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override {
        return {};
    }

    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override {
        return {};
    }

    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getExpressionMeshIndices(std::uint16_t expressionIndex) const override {
        return {};
    }

    ConstArrayView<DeformationType> getExpressionMeshDeformationTypes(std::uint16_t expressionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getExpressionAnimatedMapIndices(std::uint16_t expressionIndex) const override {
        return {};
    }

    std::uint16_t getExpressionFunctionIndex(std::uint16_t expressionIndex) const override {
        return {};
    }

    ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getExpressionRegionIndices(std::uint16_t expressionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override {
        return {};
    }

    // SplitExpressionFunctionReader methods
    std::uint16_t getSplitExpressionFunctionCount() const override {
        return {};
    }

    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex) const override {
        return {};
    }

    // SubtractExpressionFunctionReader methods
    std::uint16_t getSubtractExpressionFunctionCount() const override {
        return {};
    }

    std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex) const override {
        return {};
    }

    std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex) const override {
        return {};
    }

    float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex) const override {
        return {};
    }

    float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex) const override {
        return {};
    }

    // SumExpressionFunctionReader methods
    std::uint16_t getSumExpressionFunctionCount() const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex) const override {
        return {};
    }

    ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t functionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t functionIndex) const override {
        return {};
    }

    ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t functionIndex) const override {
        return {};
    }

    // PhaseExpressionFunctionReader methods
    std::uint16_t getPhaseExpressionFunctionCount() const override {
        return {};
    }

    std::uint16_t getPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override {
        return {};
    }

    std::uint16_t getPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex) const override {
        return {};
    }

    // JointGroupReader methods
    std::uint16_t getJointGroupCount() const override {
        return {};
    }

    StringView getJointGroupName(std::uint16_t jointGroupIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        return {};
    }

    // JointReader methods
    std::uint16_t getJointCount() const override {
        return {};
    }

    StringView getJointName(std::uint16_t jointIndex) const override {
        return {};
    }

    rdf::Vector3 getJointColor(std::uint16_t jointIndex) const override {
        return {};
    }

    float getJointRadius(std::uint16_t jointIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getJointHierarchy() const override {
        return {};
    }

    // LODReader methods
    std::uint16_t getLODCount() const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getLODPSDNetIndices(std::uint16_t lod) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getLODJointIndices(std::uint16_t lod) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getLODBlendShapeChannelIndices(std::uint16_t lod) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getLODAnimatedMapChannelIndices(std::uint16_t lod) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getLODMeshIndices(std::uint16_t lod) const override {
        return {};
    }

    // MeshReader methods
    std::uint16_t getMeshCount() const override {
        return {};
    }

    StringView getMeshName(std::uint16_t meshIndex) const override {
        return {};
    }

    std::uint16_t getMeshShaderIndex(std::uint16_t meshIndex) const override {
        return {};
    }

    bool getMeshExportedToRig(std::uint16_t meshIndex) const override {
        return {};
    }

    std::uint32_t getMeshVertexCount(std::uint16_t meshIndex) const override {
        return {};
    }

    std::uint32_t getMeshUVCount(std::uint16_t meshIndex) const override {
        return {};
    }

    std::uint32_t getMeshFaceCount(std::uint16_t meshIndex) const override {
        return {};
    }

    ConstArrayView<std::uint32_t> getMeshFaceVertexIndices(std::uint16_t meshIndex, std::uint32_t faceIndex) const override {
        return {};
    }

    std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t meshIndex) const override {
        return {};
    }

    std::uint16_t getMeshBlendShapeChannelCount(std::uint16_t meshIndex) const override {
        return {};
    }

    // MixRegionReader methods
    std::uint16_t getMixRegionCount() const override {
        return {};
    }

    StringView getMixRegionName(std::uint16_t mixRegionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getMixRegionJointIndices(std::uint16_t mixRegionIndex) const override {
        return {};
    }

    ConstArrayView<float> getMixRegionJointWeights(std::uint16_t mixRegionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getMixRegionSplitMapIndices(std::uint16_t mixRegionIndex) const override {
        return {};
    }

    // PSDDefinitionReader methods
    std::uint16_t getPSDDefinitionCount() const override {
        return {};
    }

    StringView getPSDDefinitionName(std::uint16_t psdDefinitionIndex) const override {
        return {};
    }

    std::uint16_t getPSDDefinitionLayer(std::uint16_t psdDefinitionIndex) const override {
        return {};
    }

    std::uint16_t getPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        return {};
    }

    std::uint16_t getPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        return {};
    }

    std::uint16_t getPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex) const override {
        return {};
    }

    // PSDNetReader methods
    std::uint16_t getPSDNetCount() const override {
        return {};
    }

    StringView getPSDNetName(std::uint16_t psdNetIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getPSDNetInputExpressionIndices(std::uint16_t psdNetIndex) const override {
        return {};
    }

    ConstArrayView<float> getPSDNetValues(std::uint16_t psdNetIndex) const override {
        return {};
    }

    std::uint16_t getPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex) const override {
        return {};
    }

    std::uint16_t getPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex) const override {
        return {};
    }

    // RBFSolverReader methods
    std::uint16_t getRBFSolverCount() const override {
        return {};
    }

    StringView getRBFSolverName(std::uint16_t solverIndex) const override {
        return {};
    }

    rdf::RBFSolverType getRBFSolverType(std::uint16_t solverIndex) const override {
        return {};
    }

    rdf::RBFDistanceMethod getRBFSolverDistanceMethod(std::uint16_t solverIndex) const override {
        return {};
    }

    rdf::RBFFunctionType getRBFSolverFunctionType(std::uint16_t solverIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getRBFSolverInputJointIndices(std::uint16_t solverIndex) const override {
        return {};
    }

    ConstArrayView<JointAttributeType> getRBFSolverInputJointAttributes(std::uint16_t solverIndex) const override {
        return {};
    }

    ConstArrayView<JointAttributeRepresentation> getRBFSolverInputJointAttributeRepresentations(
        std::uint16_t solverIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getRBFSolverOutputPoseIndices(std::uint16_t solverIndex) const override {
        return {};
    }

    // RBFPoseReader methods
    std::uint16_t getRBFPoseCount() const override {
        return {};
    }

    StringView getRBFPoseName(std::uint16_t poseIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getRBFPoseInputRawControlIndices(std::uint16_t poseIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getRBFPoseOutputExpressionIndices(std::uint16_t poseIndex) const override {
        return {};
    }

    // RegionReader methods
    std::uint16_t getRegionCount() const override {
        return {};
    }

    StringView getRegionName(std::uint16_t regionIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getRegionJointIndices(std::uint16_t regionIndex) const override {
        return {};
    }

    // ShaderReader methods
    std::uint16_t getShaderCount() const override {
        return {};
    }

    StringView getShaderName(std::uint16_t shaderIndex) const override {
        return {};
    }

    ShaderType getShaderType(std::uint16_t shaderIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getShaderParameterIndices(std::uint16_t shaderIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getShaderInputIndices(std::uint16_t shaderIndex) const override {
        return {};
    }

    std::uint16_t getShaderParameterCount() const override {
        return {};
    }

    StringView getShaderParameterName(std::uint16_t shaderParamIndex) const override {
        return {};
    }

    float getShaderParameterValue(std::uint16_t shaderParamIndex) const override {
        return {};
    }

    std::uint16_t getShaderInputCount() const override {
        return {};
    }

    StringView getShaderInputName(std::uint16_t shaderInputIndex) const override {
        return {};
    }

    std::uint16_t getShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex) const override {
        return {};
    }

    // SkinTransferReader methods
    std::uint16_t getSkinTransferCount() const override {
        return {};
    }

    std::uint16_t getSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex) const override {
        return {};
    }

    std::uint16_t getSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex) const override {
        return {};
    }

    std::uint16_t getSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex) const override {
        return {};
    }

    std::uint16_t getSkinTransferMappingCount(std::uint16_t skinTransferIndex) const override {
        return {};
    }

    std::uint16_t getSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex, std::uint16_t mappingIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex,
                                                                    std::uint16_t mappingIndex) const override {
        return {};
    }

    // SplitJointsReader methods
    std::uint16_t getSplitJointsCount() const override {
        return {};
    }

    std::uint16_t getSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex) const override {
        return {};
    }

    float getSplitJointsMultiplier(std::uint16_t splitJointsIndex) const override {
        return {};
    }

    rdf::Vector3 getSplitJointsRotation(std::uint16_t splitJointsIndex) const override {
        return {};
    }

    // SplitMapReader methods
    std::uint16_t getSplitMapCount() const override {
        return {};
    }

    StringView getSplitMapName(std::uint16_t splitMapIndex) const override {
        return {};
    }

    std::uint16_t getSplitMapMeshIndex(std::uint16_t splitMapIndex) const override {
        return {};
    }

    ConstArrayView<float> getSplitMapWeights(std::uint16_t splitMapIndex) const override {
        return {};
    }

    // SymmetryReader methods
    ConstArrayView<std::uint16_t> getSymmetryJointMappings() const override {
        return {};
    }

    ConstArrayView<SymmetrySide> getSymmetryJointSides() const override {
        return {};
    }

    std::uint16_t getSymmetryMeshCount() const override {
        return {};
    }

    std::uint16_t getSymmetryMeshMeshIndex(std::uint16_t symmetryMeshIndex) const override {
        return {};
    }

    ConstArrayView<std::uint32_t> getSymmetryMeshVertexMappings(std::uint16_t symmetryMeshIndex) const override {
        return {};
    }

    ConstArrayView<SymmetrySide> getSymmetryMeshVertexSides(std::uint16_t symmetryMeshIndex) const override {
        return {};
    }

    // TextureMapReader methods
    std::uint16_t getTextureMapCount() const override {
        return {};
    }

    StringView getTextureMapName(std::uint16_t textureMapIndex) const override {
        return {};
    }

    std::uint16_t getTextureMapTypeIndex(std::uint16_t textureMapIndex) const override {
        return {};
    }

    bool getTextureMapBase(std::uint16_t textureMapIndex) const override {
        return {};
    }

    // TextureMapTypeReader methods
    std::uint16_t getTextureMapTypeCount() const override {
        return {};
    }

    StringView getTextureMapTypeName(std::uint16_t mapTypeIndex) const override {
        return {};
    }

    // TextureMaskReader methods
    std::uint16_t getTextureMaskCount() const override {
        return {};
    }

    StringView getTextureMaskName(std::uint16_t textureMaskIndex) const override {
        return {};
    }

    // TwistReader methods
    std::uint16_t getTwistCount() const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getTwistInputJointIndices(std::uint16_t twistIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getTwistOutputJointIndices(std::uint16_t twistIndex) const override {
        return {};
    }

    // SwingReader methods
    std::uint16_t getSwingCount() const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSwingInputJointIndices(std::uint16_t swingIndex) const override {
        return {};
    }

    ConstArrayView<std::uint16_t> getSwingOutputJointIndices(std::uint16_t swingIndex) const override {
        return {};
    }
};

}  // namespace dnac2

#if defined(__clang__) || defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
#if defined(_MSC_VER) && !defined(__clang__)
    #pragma warning(pop)
#endif
