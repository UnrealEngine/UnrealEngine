// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/BaseImpl.h"
#include "rdf/TypeDefs.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cassert>
#include <cstddef>
#include <cstring>
#include <tuple>
#include <utility>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

template<class TContainer, typename... Args>
void ensureHasSize(TContainer& target, std::size_t size, Args&&... args) {
    target.reserve(size);
    while (target.size() < size) {
        target.push_back(typename TContainer::value_type(std::forward<Args>(args)...));
    }
}

template<class TWriterBase>
class WriterImpl : public TWriterBase, public virtual BaseImpl {
public:
    using WriterInterface = TWriterBase;

public:
    explicit WriterImpl(MemoryResource* memRes_);

    // DescriptorWriter methods
    void setTranslationUnit(TranslationUnit translationUnit) override;
    void setRotationUnit(RotationUnit rotationUnit) override;
    void setCoordinateSystem(CoordinateSystem coordinateSystem) override;
    void setRotationSequence(RotationSequence rotationSequence) override;
    void setRotationSign(RotationSign rotationSign) override;
    void setFaceWindingOrder(FaceWindingOrder faceWindingOrder) override;
    void setDBComplexity(const char* dbComplexity) override;
    void setDBName(const char* dbName) override;

    // ControlWriter methods
    void clearGUIControls() override;
    void setGUIControlName(std::uint16_t guiControlIndex, const char* name) override;
    void setGUIControlFromValue(std::uint16_t guiControlIndex, float fromValue) override;
    void setGUIControlToValue(std::uint16_t guiControlIndex, float toValue) override;
    void clearControls() override;
    void setControlName(std::uint16_t controlIndex, const char* name) override;
    void setControlType(std::uint16_t controlIndex, ControlType type) override;
    void setControlExportedToRig(std::uint16_t controlIndex, bool isExportedToRig) override;
    void setControlFromValue(std::uint16_t controlIndex, float fromValue) override;
    void setControlToValue(std::uint16_t controlIndex, float toValue) override;
    void clearGUIToRaw() override;
    void setGUIToRawInputIndex(std::uint16_t mappingIndex, std::uint16_t inputIndex) override;
    void setGUIToRawOutputIndex(std::uint16_t mappingIndex, std::uint16_t outputIndex) override;
    void setGUIToRawFromValue(std::uint16_t mappingIndex, float fromValue) override;
    void setGUIToRawToValue(std::uint16_t mappingIndex, float toValue) override;
    void setGUIToRawSlopeValue(std::uint16_t mappingIndex, float slopeValue) override;
    void setGUIToRawCutValue(std::uint16_t mappingIndex, float cutValue) override;

    // JointWriter methods
    void clearJoints() override;
    void setJointName(std::uint16_t jointIndex, const char* name) override;
    void setJointColor(std::uint16_t jointIndex, Vector3 color) override;
    void setJointRadius(std::uint16_t jointIndex, float radius) override;
    void setJointHierarchy(const std::uint16_t* jointIndices, std::uint16_t count) override;

    // JointGroupWriter methods
    void clearJointGroups() override;
    void setJointGroupName(std::uint16_t jointGroupIndex, const char* name) override;
    void setJointGroupJointIndices(std::uint16_t jointGroupIndex,
                                   const std::uint16_t* jointIndices,
                                   std::uint16_t count) override;

    // RegionWriter methods
    void clearRegions() override;
    void setRegionName(std::uint16_t regionIndex, const char* name) override;
    void setRegionJointIndices(std::uint16_t regionIndex, const std::uint16_t* jointIndices, std::uint16_t count) override;

    // TextureMaskWriter methods
    void clearTextureMasks() override;
    void setTextureMaskName(std::uint16_t textureMaskIndex, const char* name) override;

    // TextureMapTypeWriter methods
    void clearTextureMapTypes() override;
    void setTextureMapTypeName(std::uint16_t mapTypeIndex, const char* name) override;

    // TextureMapWriter methods
    void clearTextureMaps() override;
    void setTextureMapName(std::uint16_t textureMapIndex, const char* name) override;
    void setTextureMapTypeIndex(std::uint16_t textureMapIndex, std::uint16_t textureMapTypeIndex) override;
    void setTextureMapBase(std::uint16_t textureMapIndex, bool isBase) override;

    // ShaderWriter methods
    void clearShaders() override;
    void setShaderName(std::uint16_t shaderIndex, const char* name) override;
    void setShaderType(std::uint16_t shaderIndex, ShaderType shaderType) override;
    void setShaderParameterIndices(std::uint16_t shaderIndex,
                                   const std::uint16_t* shaderParamIndices,
                                   std::uint16_t count) override;
    void setShaderInputIndices(std::uint16_t shaderIndex, const std::uint16_t* shaderInputIndices, std::uint16_t count) override;
    void clearShaderParameters() override;
    void setShaderParameterName(std::uint16_t shaderParamIndex, const char* name) override;
    void setShaderParameterValue(std::uint16_t shaderParamIndex, float value) override;
    void clearShaderInputs() override;
    void setShaderInputName(std::uint16_t shaderInputIndex, const char* name) override;
    void setShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex, std::uint16_t textureMapTypeIndex) override;

    // MeshWriter methods
    void clearMeshes() override;
    void setMeshName(std::uint16_t meshIndex, const char* name) override;
    void setMeshShaderIndex(std::uint16_t meshIndex, std::uint16_t shaderIndex) override;
    void setMeshExportedToRig(std::uint16_t meshIndex, bool isExportedToRig) override;
    void setMeshVertexCount(std::uint16_t meshIndex, std::uint32_t vertexCount) override;
    void setMeshUVCount(std::uint16_t meshIndex, std::uint32_t uvCount) override;
    void setMeshFaceCount(std::uint16_t meshIndex, std::uint32_t faceCount) override;
    void setMeshFaceVertexIndices(std::uint16_t meshIndex,
                                  std::uint32_t faceIndex,
                                  const std::uint32_t* vertexIndices,
                                  std::uint32_t vertexCount) override;
    void setMeshMaximumInfluencePerVertex(std::uint16_t meshIndex, std::uint16_t maxInfluencePerVertex) override;
    void setMeshBlendShapeChannelCount(std::uint16_t meshIndex, std::uint16_t blendShapeChannelCount) override;

    // AnimatedMapWriter methods
    void clearAnimatedMaps() override;
    void setAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex, std::uint16_t textureMapIndex) override;
    void setAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex,
                                          const std::uint16_t* textureMaskIndices,
                                          std::uint16_t count) override;

    // SplitJointsWriter methods
    void clearSplitJoints() override;
    void setSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex, std::uint16_t jointGroupIndex) override;
    void setSplitJointsMultiplier(std::uint16_t splitJointsIndex, float multiplier) override;
    void setSplitJointsRotation(std::uint16_t splitJointsIndex, Vector3 rotation) override;

    // SplitMapWriter methods
    void clearSplitMaps() override;
    void setSplitMapName(std::uint16_t splitMapIndex, const char* name) override;
    void setSplitMapMeshIndex(std::uint16_t splitMapIndex, std::uint16_t meshIndex) override;
    void setSplitMapWeights(std::uint16_t splitMapIndex, const float* weights, std::uint32_t count) override;

    // SplitExpressionFunctionWriter methods
    void clearSplitExpressionFunctions() override;
    void setSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex,
                                                         std::uint16_t sourceExpressionIndex) override;
    void setSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex,
                                                   const std::uint16_t* splitMapIndices,
                                                   std::uint16_t count) override;
    void setSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex,
                                                      const std::uint16_t* splitJointsIndices,
                                                      std::uint16_t count) override;

    // SubtractExpressionFunctionWriter methods
    void clearSubtractExpressionFunctions() override;
    void setSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex,
                                                             std::uint16_t minuendExpressionIndex) override;
    void setSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex,
                                                                std::uint16_t subtrahendExpressionIndex) override;
    void setSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex, float minuendMultiplier) override;
    void setSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex, float subtrahendMultiplier) override;

    // SumExpressionFunctionWriter methods
    void clearSumExpressionFunctions() override;
    void setSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex,
                                                   const std::uint16_t* expressionIndices,
                                                   std::uint16_t count) override;
    void setSumExpressionFunctionMultipliers(std::uint16_t functionIndex, const float* multipliers, std::uint16_t count) override;

    // PhaseExpressionFunctionWriter methods
    void clearPhaseExpressionFunctions() override;
    void setPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex,
                                                         std::uint16_t sourceExpressionIndex) override;
    void setPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex,
                                                         std::uint16_t sourceExpressionPhase) override;

    // ExpressionWriter methods
    void clearExpressions() override;
    void setExpressionName(std::uint16_t expressionIndex, const char* name) override;
    void setExpressionType(std::uint16_t expressionIndex, ExpressionType type) override;
    void setExpressionExportedToRig(std::uint16_t expressionIndex, bool isExported) override;
    void setExpressionPhaseCount(std::uint16_t expressionIndex, std::uint16_t phaseCount) override;
    void setExpressionControlIndex(std::uint16_t expressionIndex, std::uint16_t controlIndex) override;
    void setExpressionMeshIndices(std::uint16_t expressionIndex, const std::uint16_t* meshIndices, std::uint16_t count) override;
    void setExpressionMeshDeformationTypes(std::uint16_t expressionIndex,
                                           const DeformationType* deformationTypes,
                                           std::uint16_t count) override;
    void setExpressionAnimatedMapIndices(std::uint16_t expressionIndex,
                                         const std::uint16_t* animatedMapIndices,
                                         std::uint16_t count) override;
    void setExpressionFunctionIndex(std::uint16_t expressionIndex, std::uint16_t functionIndex) override;
    void setExpressionFunctionType(std::uint16_t expressionIndex, ExpressionFunctionType functionType) override;
    void setExpressionRegionIndices(std::uint16_t expressionIndex,
                                    const std::uint16_t* regionIndices,
                                    std::uint16_t count) override;

    // PSDDefinitionWriter methods
    void clearPSDDefinitions() override;
    void setPSDDefinitionName(std::uint16_t psdDefinitionIndex, const char* name) override;
    void setPSDDefinitionLayer(std::uint16_t psdDefinitionIndex, std::uint16_t layer) override;
    void setPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex, std::uint16_t complexExpressionIndex) override;
    void setPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex, std::uint16_t targetExpressionIndex) override;
    void setPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex,
                                                   std::uint16_t correctiveExpressionIndex) override;

    // PSDNetWriter methods
    void clearPSDNets() override;
    void setPSDNetName(std::uint16_t psdNetIndex, const char* name) override;
    void setPSDNetInputExpressionIndices(std::uint16_t psdNetIndex,
                                         const std::uint16_t* inputIndices,
                                         std::uint16_t count) override;
    void setPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex, std::uint16_t outputIndex) override;
    void setPSDNetValues(std::uint16_t psdNetIndex, const float* values, std::uint16_t count) override;
    void setPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex, std::uint16_t psdDefinitionIndex) override;

    // LODWriter methods
    void clearLODs() override;
    void setLODPSDNetIndices(std::uint16_t lod, const std::uint16_t* psdNetIndices, std::uint16_t count) override;
    void setLODJointIndices(std::uint16_t lod, const std::uint16_t* jointIndices, std::uint16_t count) override;
    void setLODBlendShapeChannelIndices(std::uint16_t lod,
                                        const std::uint16_t* blendShapeChannelIndices,
                                        std::uint16_t count) override;
    void setLODAnimatedMapChannelIndices(std::uint16_t lod,
                                         const std::uint16_t* animatedMapChannelIndices,
                                         std::uint16_t count) override;
    void setLODMeshIndices(std::uint16_t lod, const std::uint16_t* meshIndices, std::uint16_t count) override;

    // MixRegionWriter methods
    void clearMixRegions() override;
    void setMixRegionName(std::uint16_t mixRegionIndex, const char* name) override;
    void setMixRegionJointIndices(std::uint16_t mixRegionIndex, const std::uint16_t* jointIndices, std::uint16_t count) override;
    void setMixRegionJointWeights(std::uint16_t mixRegionIndex, const float* jointWeights, std::uint16_t count) override;
    void setMixRegionSplitMapIndices(std::uint16_t mixRegionIndex,
                                     const std::uint16_t* splitMapIndices,
                                     std::uint16_t count) override;

    // SymmetryWriter methods
    void setSymmetryJointMappings(const std::uint16_t* jointMapping, std::uint16_t count) override;
    void setSymmetryJointSides(const SymmetrySide* jointSide, std::uint16_t count) override;
    void clearSymmetryMeshes() override;
    void setSymmetryMeshMeshIndex(std::uint16_t symmetryMeshIndex, std::uint16_t meshIndex) override;
    void setSymmetryMeshVertexMappings(std::uint16_t symmetryMeshIndex,
                                       const std::uint32_t* vertexMapping,
                                       std::uint32_t count) override;
    void setSymmetryMeshVertexSides(std::uint16_t symmetryMeshIndex,
                                    const SymmetrySide* vertexSide,
                                    std::uint32_t count) override;

    // RBFSolverWriter methods
    void clearRBFSolvers() override;
    void setRBFSolverName(std::uint16_t solverIndex, const char* name) override;
    void setRBFSolverType(std::uint16_t solverIndex, RBFSolverType solverType) override;
    void setRBFSolverDistanceMethod(std::uint16_t solverIndex, RBFDistanceMethod distanceMethod) override;
    void setRBFSolverFunctionType(std::uint16_t solverIndex, RBFFunctionType functionType) override;
    void setRBFSolverInputJointIndices(std::uint16_t solverIndex,
                                       const std::uint16_t* jointIndices,
                                       std::uint16_t count) override;
    void setRBFSolverInputJointAttributes(std::uint16_t solverIndex,
                                          const JointAttributeType* jointAttributes,
                                          std::uint16_t count) override;
    void setRBFSolverInputJointAttributeRepresentations(std::uint16_t solverIndex,
                                                        const JointAttributeRepresentation* jointAttributeRepresentations,
                                                        std::uint16_t count) override;
    void setRBFSolverOutputPoseIndices(std::uint16_t solverIndex, const std::uint16_t* poseIndices, std::uint16_t count) override;

    // RBFPoseWriter methods
    void clearRBFPoses() override;
    void setRBFPoseName(std::uint16_t poseIndex, const char* name) override;
    void setRBFPoseInputRawControlIndices(std::uint16_t poseIndex,
                                          const std::uint16_t* rawControlIndices,
                                          std::uint16_t count) override;
    void setRBFPoseOutputExpressionIndices(std::uint16_t poseIndex,
                                           const std::uint16_t* expressionIndices,
                                           std::uint16_t count) override;

    // TwistWriter methods
    void clearTwists() override;
    void setTwistInputJointIndices(std::uint16_t twistIndex, const std::uint16_t* jointIndices, std::uint16_t count) override;
    void setTwistOutputJointIndices(std::uint16_t twistIndex, const std::uint16_t* jointIndices, std::uint16_t count) override;

    // SwingWriter methods
    void clearSwings() override;
    void setSwingInputJointIndices(std::uint16_t swingIndex, const std::uint16_t* jointIndices, std::uint16_t count) override;
    void setSwingOutputJointIndices(std::uint16_t swingIndex, const std::uint16_t* jointIndices, std::uint16_t count) override;

    // SkinTransferWriter methods
    void clearSkinTransfers() override;
    void setSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) override;
    void setSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) override;
    void setSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) override;
    void clearSkinTransferMappings(std::uint16_t skinTransferIndex) override;
    void setSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex,
                                         std::uint16_t mappingIndex,
                                         std::uint16_t jointIndex) override;
    void setSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex,
                                           std::uint16_t mappingIndex,
                                           const std::uint16_t* jointIndices,
                                           std::uint16_t count) override;
};

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4589)
#endif
template<class TWriterBase>
WriterImpl<TWriterBase>::WriterImpl(MemoryResource* memRes_) :
    BaseImpl{memRes_} {
}

#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4505)
#endif

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTranslationUnit(TranslationUnit translationUnit) {
    rigDefinition.descriptor.translationUnit = translationUnit;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRotationUnit(RotationUnit rotationUnit) {
    rigDefinition.descriptor.rotationUnit = rotationUnit;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setCoordinateSystem(CoordinateSystem coordinateSystem) {
    rigDefinition.descriptor.xAxis = coordinateSystem.xAxis;
    rigDefinition.descriptor.yAxis = coordinateSystem.yAxis;
    rigDefinition.descriptor.zAxis = coordinateSystem.zAxis;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRotationSequence(RotationSequence rotationSequence) {
    rigDefinition.descriptor.rotationSequence = rotationSequence;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRotationSign(RotationSign rotationSign) {
    rigDefinition.descriptor.rotationSignX = rotationSign.x;
    rigDefinition.descriptor.rotationSignY = rotationSign.y;
    rigDefinition.descriptor.rotationSignZ = rotationSign.z;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setFaceWindingOrder(FaceWindingOrder faceWindingOrder) {
    rigDefinition.descriptor.faceWindingOrder = faceWindingOrder;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setDBComplexity(const char* dbComplexity) {
    rigDefinition.descriptor.dbComplexity = dbComplexity;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setDBName(const char* dbName) {
    rigDefinition.descriptor.dbName = dbName;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearGUIControls() {
    rigDefinition.guiControls.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIControlName(std::uint16_t guiControlIndex, const char* name) {
    ensureHasSize(rigDefinition.guiControls, guiControlIndex + 1ul, memRes);
    rigDefinition.guiControls[guiControlIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIControlFromValue(std::uint16_t guiControlIndex, float fromValue) {
    ensureHasSize(rigDefinition.guiControls, guiControlIndex + 1ul, memRes);
    rigDefinition.guiControls[guiControlIndex].fromValue = fromValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIControlToValue(std::uint16_t guiControlIndex, float toValue) {
    ensureHasSize(rigDefinition.guiControls, guiControlIndex + 1ul, memRes);
    rigDefinition.guiControls[guiControlIndex].toValue = toValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearControls() {
    rigDefinition.controls.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setControlName(std::uint16_t controlIndex, const char* name) {
    ensureHasSize(rigDefinition.controls, controlIndex + 1ul, memRes);
    rigDefinition.controls[controlIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setControlType(std::uint16_t controlIndex, ControlType type) {
    ensureHasSize(rigDefinition.controls, controlIndex + 1ul, memRes);
    rigDefinition.controls[controlIndex].type = type;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setControlExportedToRig(std::uint16_t controlIndex, bool isExportedToRig) {
    ensureHasSize(rigDefinition.controls, controlIndex + 1ul, memRes);
    rigDefinition.controls[controlIndex].isExportedToRig = isExportedToRig;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setControlFromValue(std::uint16_t controlIndex, float fromValue) {
    ensureHasSize(rigDefinition.controls, controlIndex + 1ul, memRes);
    rigDefinition.controls[controlIndex].fromValue = fromValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setControlToValue(std::uint16_t controlIndex, float toValue) {
    ensureHasSize(rigDefinition.controls, controlIndex + 1ul, memRes);
    rigDefinition.controls[controlIndex].toValue = toValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearGUIToRaw() {
    rigDefinition.guiToRawMappings.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIToRawInputIndex(std::uint16_t mappingIndex, std::uint16_t inputIndex) {
    ensureHasSize(rigDefinition.guiToRawMappings, mappingIndex + 1ul);
    rigDefinition.guiToRawMappings[mappingIndex].inputIndex = inputIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIToRawOutputIndex(std::uint16_t mappingIndex, std::uint16_t outputIndex) {
    ensureHasSize(rigDefinition.guiToRawMappings, mappingIndex + 1ul);
    rigDefinition.guiToRawMappings[mappingIndex].outputIndex = outputIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIToRawFromValue(std::uint16_t mappingIndex, float fromValue) {
    ensureHasSize(rigDefinition.guiToRawMappings, mappingIndex + 1ul);
    rigDefinition.guiToRawMappings[mappingIndex].fromValue = fromValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIToRawToValue(std::uint16_t mappingIndex, float toValue) {
    ensureHasSize(rigDefinition.guiToRawMappings, mappingIndex + 1ul);
    rigDefinition.guiToRawMappings[mappingIndex].toValue = toValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIToRawSlopeValue(std::uint16_t mappingIndex, float slopeValue) {
    ensureHasSize(rigDefinition.guiToRawMappings, mappingIndex + 1ul);
    rigDefinition.guiToRawMappings[mappingIndex].slopeValue = slopeValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setGUIToRawCutValue(std::uint16_t mappingIndex, float cutValue) {
    ensureHasSize(rigDefinition.guiToRawMappings, mappingIndex + 1ul);
    rigDefinition.guiToRawMappings[mappingIndex].cutValue = cutValue;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearJoints() {
    rigDefinition.joints.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setJointName(std::uint16_t jointIndex, const char* name) {
    ensureHasSize(rigDefinition.joints, jointIndex + 1ul, memRes);
    rigDefinition.joints[jointIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setJointColor(std::uint16_t jointIndex, Vector3 color) {
    ensureHasSize(rigDefinition.joints, jointIndex + 1ul, memRes);
    rigDefinition.joints[jointIndex].colorR = color.x;
    rigDefinition.joints[jointIndex].colorG = color.y;
    rigDefinition.joints[jointIndex].colorB = color.z;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setJointRadius(std::uint16_t jointIndex, float radius) {
    ensureHasSize(rigDefinition.joints, jointIndex + 1ul, memRes);
    rigDefinition.joints[jointIndex].radius = radius;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setJointHierarchy(const std::uint16_t* jointIndices, std::uint16_t count) {
    rigDefinition.jointHierarchy.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearJointGroups() {
    rigDefinition.jointGroups.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setJointGroupName(std::uint16_t jointGroupIndex, const char* name) {
    ensureHasSize(rigDefinition.jointGroups, jointGroupIndex + 1ul, memRes);
    rigDefinition.jointGroups[jointGroupIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setJointGroupJointIndices(std::uint16_t jointGroupIndex,
                                                               const std::uint16_t* jointIndices,
                                                               std::uint16_t count) {
    ensureHasSize(rigDefinition.jointGroups, jointGroupIndex + 1ul, memRes);
    rigDefinition.jointGroups[jointGroupIndex].jointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearRegions() {
    rigDefinition.regions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRegionName(std::uint16_t regionIndex, const char* name) {
    ensureHasSize(rigDefinition.regions, regionIndex + 1ul, memRes);
    rigDefinition.regions[regionIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRegionJointIndices(std::uint16_t regionIndex,
                                                           const std::uint16_t* jointIndices,
                                                           std::uint16_t count) {
    ensureHasSize(rigDefinition.regions, regionIndex + 1ul, memRes);
    rigDefinition.regions[regionIndex].jointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearTextureMasks() {
    rigDefinition.textureMaskNames.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTextureMaskName(std::uint16_t textureMaskIndex, const char* name) {
    ensureHasSize(rigDefinition.textureMaskNames, textureMaskIndex + 1ul, memRes);
    rigDefinition.textureMaskNames[textureMaskIndex] = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearTextureMapTypes() {
    rigDefinition.textureMapTypeNames.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTextureMapTypeName(std::uint16_t mapTypeIndex, const char* name) {
    ensureHasSize(rigDefinition.textureMapTypeNames, mapTypeIndex + 1ul, memRes);
    rigDefinition.textureMapTypeNames[mapTypeIndex] = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearTextureMaps() {
    rigDefinition.textureMaps.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTextureMapName(std::uint16_t textureMapIndex, const char* name) {
    ensureHasSize(rigDefinition.textureMaps, textureMapIndex + 1ul, memRes);
    rigDefinition.textureMaps[textureMapIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTextureMapTypeIndex(std::uint16_t textureMapIndex, std::uint16_t textureMapTypeIndex) {
    ensureHasSize(rigDefinition.textureMaps, textureMapIndex + 1ul, memRes);
    rigDefinition.textureMaps[textureMapIndex].textureMapTypeIndex = textureMapTypeIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTextureMapBase(std::uint16_t textureMapIndex, bool isBase) {
    ensureHasSize(rigDefinition.textureMaps, textureMapIndex + 1ul, memRes);
    rigDefinition.textureMaps[textureMapIndex].isBase = isBase;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearShaders() {
    rigDefinition.shaders.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderName(std::uint16_t shaderIndex, const char* name) {
    ensureHasSize(rigDefinition.shaders, shaderIndex + 1ul, memRes);
    rigDefinition.shaders[shaderIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderType(std::uint16_t shaderIndex, ShaderType shaderType) {
    ensureHasSize(rigDefinition.shaders, shaderIndex + 1ul, memRes);
    rigDefinition.shaders[shaderIndex].type = shaderType;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderParameterIndices(std::uint16_t shaderIndex,
                                                               const std::uint16_t* shaderParamIndices,
                                                               std::uint16_t count) {
    ensureHasSize(rigDefinition.shaders, shaderIndex + 1ul, memRes);
    rigDefinition.shaders[shaderIndex].paramIndices.assign(shaderParamIndices, shaderParamIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderInputIndices(std::uint16_t shaderIndex,
                                                           const std::uint16_t* shaderInputIndices,
                                                           std::uint16_t count) {
    ensureHasSize(rigDefinition.shaders, shaderIndex + 1ul, memRes);
    rigDefinition.shaders[shaderIndex].inputIndices.assign(shaderInputIndices, shaderInputIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearShaderParameters() {
    rigDefinition.shaderParams.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderParameterName(std::uint16_t shaderParamIndex, const char* name) {
    ensureHasSize(rigDefinition.shaderParams, shaderParamIndex + 1ul, memRes);
    rigDefinition.shaderParams[shaderParamIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderParameterValue(std::uint16_t shaderParamIndex, float value) {
    ensureHasSize(rigDefinition.shaderParams, shaderParamIndex + 1ul, memRes);
    rigDefinition.shaderParams[shaderParamIndex].value = value;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearShaderInputs() {
    rigDefinition.shaderInputs.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderInputName(std::uint16_t shaderInputIndex, const char* name) {
    ensureHasSize(rigDefinition.shaderInputs, shaderInputIndex + 1ul, memRes);
    rigDefinition.shaderInputs[shaderInputIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex,
                                                                       std::uint16_t textureMapTypeIndex) {
    ensureHasSize(rigDefinition.shaderInputs, shaderInputIndex + 1ul, memRes);
    rigDefinition.shaderInputs[shaderInputIndex].textureMapTypeIndex = textureMapTypeIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearMeshes() {
    rigDefinition.meshes.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshName(std::uint16_t meshIndex, const char* name) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshShaderIndex(std::uint16_t meshIndex, std::uint16_t shaderIndex) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].shaderIndex = shaderIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshExportedToRig(std::uint16_t meshIndex, bool isExportedToRig) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].isExportedToRig = isExportedToRig;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshVertexCount(std::uint16_t meshIndex, std::uint32_t vertexCount) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].vertexCount = vertexCount;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshUVCount(std::uint16_t meshIndex, std::uint32_t uvCount) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].uvCount = uvCount;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshFaceCount(std::uint16_t meshIndex, std::uint32_t faceCount) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].faces.resize(faceCount, Face{memRes});
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshFaceVertexIndices(std::uint16_t meshIndex,
                                                              std::uint32_t faceIndex,
                                                              const std::uint32_t* vertexIndices,
                                                              std::uint32_t vertexCount) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    ensureHasSize(rigDefinition.meshes[meshIndex].faces, faceIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].faces[faceIndex].vertexIndices.assign(vertexIndices, vertexIndices + vertexCount);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshMaximumInfluencePerVertex(std::uint16_t meshIndex,
                                                                      std::uint16_t maxInfluencePerVertex) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].maxInfluencesPerVertex = maxInfluencePerVertex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMeshBlendShapeChannelCount(std::uint16_t meshIndex,
                                                                   std::uint16_t blendShapeChannelCount) {
    ensureHasSize(rigDefinition.meshes, meshIndex + 1ul, memRes);
    rigDefinition.meshes[meshIndex].blendShapeChannelCount = blendShapeChannelCount;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearAnimatedMaps() {
    rigDefinition.animatedMaps.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex,
                                                                   std::uint16_t textureMapIndex) {
    ensureHasSize(rigDefinition.animatedMaps, animatedMapIndex + 1ul, memRes);
    rigDefinition.animatedMaps[animatedMapIndex].textureMapIndex = textureMapIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex,
                                                                      const std::uint16_t* textureMaskIndices,
                                                                      std::uint16_t count) {
    ensureHasSize(rigDefinition.animatedMaps, animatedMapIndex + 1ul, memRes);
    rigDefinition.animatedMaps[animatedMapIndex].textureMaskIndices.assign(textureMaskIndices, textureMaskIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSplitJoints() {
    rigDefinition.splitJoints.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex,
                                                                   std::uint16_t jointGroupIndex) {
    ensureHasSize(rigDefinition.splitJoints, splitJointsIndex + 1ul);
    rigDefinition.splitJoints[splitJointsIndex].jointGroupIndex = jointGroupIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitJointsMultiplier(std::uint16_t splitJointsIndex, float multiplier) {
    ensureHasSize(rigDefinition.splitJoints, splitJointsIndex + 1ul);
    rigDefinition.splitJoints[splitJointsIndex].multiplier = multiplier;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitJointsRotation(std::uint16_t splitJointsIndex, Vector3 rotation) {
    ensureHasSize(rigDefinition.splitJoints, splitJointsIndex + 1ul);
    rigDefinition.splitJoints[splitJointsIndex].rotationX = rotation.x;
    rigDefinition.splitJoints[splitJointsIndex].rotationY = rotation.y;
    rigDefinition.splitJoints[splitJointsIndex].rotationZ = rotation.z;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSplitMaps() {
    rigDefinition.splitMaps.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitMapName(std::uint16_t splitMapIndex, const char* name) {
    ensureHasSize(rigDefinition.splitMaps, splitMapIndex + 1ul, memRes);
    rigDefinition.splitMaps[splitMapIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitMapMeshIndex(std::uint16_t splitMapIndex, std::uint16_t meshIndex) {
    ensureHasSize(rigDefinition.splitMaps, splitMapIndex + 1ul, memRes);
    rigDefinition.splitMaps[splitMapIndex].meshIndex = meshIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitMapWeights(std::uint16_t splitMapIndex, const float* weights, std::uint32_t count) {
    ensureHasSize(rigDefinition.splitMaps, splitMapIndex + 1ul, memRes);
    rigDefinition.splitMaps[splitMapIndex].weights.assign(weights, weights + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSplitExpressionFunctions() {
    rigDefinition.splitFunctions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex,
                                                                                     std::uint16_t sourceExpressionIndex) {
    ensureHasSize(rigDefinition.splitFunctions, functionIndex + 1ul, memRes);
    rigDefinition.splitFunctions[functionIndex].sourceExpressionIndex = sourceExpressionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex,
                                                                               const std::uint16_t* splitMapIndices,
                                                                               std::uint16_t count) {
    ensureHasSize(rigDefinition.splitFunctions, functionIndex + 1ul, memRes);
    rigDefinition.splitFunctions[functionIndex].splitMapIndices.assign(splitMapIndices, splitMapIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex,
                                                                                  const std::uint16_t* splitJointsIndices,
                                                                                  std::uint16_t count) {
    ensureHasSize(rigDefinition.splitFunctions, functionIndex + 1ul, memRes);
    rigDefinition.splitFunctions[functionIndex].splitJointsIndices.assign(splitJointsIndices, splitJointsIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSubtractExpressionFunctions() {
    rigDefinition.subtractFunctions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex,
                                                                                         std::uint16_t minuendExpressionIndex) {
    ensureHasSize(rigDefinition.subtractFunctions, functionIndex + 1ul);
    rigDefinition.subtractFunctions[functionIndex].minuendExpressionIndex = minuendExpressionIndex;
}

template<class TWriterBase>
inline void
WriterImpl<TWriterBase>::setSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex,
                                                                                std::uint16_t subtrahendExpressionIndex) {
    ensureHasSize(rigDefinition.subtractFunctions, functionIndex + 1ul);
    rigDefinition.subtractFunctions[functionIndex].subtrahendExpressionIndex = subtrahendExpressionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex,
                                                                                    float minuendMultiplier) {
    ensureHasSize(rigDefinition.subtractFunctions, functionIndex + 1ul);
    rigDefinition.subtractFunctions[functionIndex].minuendMultiplier = minuendMultiplier;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex,
                                                                                       float subtrahendMultiplier) {
    ensureHasSize(rigDefinition.subtractFunctions, functionIndex + 1ul);
    rigDefinition.subtractFunctions[functionIndex].subtrahendMultiplier = subtrahendMultiplier;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSumExpressionFunctions() {
    rigDefinition.sumFunctions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex,
                                                                               const std::uint16_t* expressionIndices,
                                                                               std::uint16_t count) {
    ensureHasSize(rigDefinition.sumFunctions, functionIndex + 1ul, memRes);
    rigDefinition.sumFunctions[functionIndex].expressionIndices.assign(expressionIndices, expressionIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSumExpressionFunctionMultipliers(std::uint16_t functionIndex,
                                                                         const float* multipliers,
                                                                         std::uint16_t count) {
    ensureHasSize(rigDefinition.sumFunctions, functionIndex + 1ul, memRes);
    rigDefinition.sumFunctions[functionIndex].multipliers.assign(multipliers, multipliers + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearPhaseExpressionFunctions() {
    rigDefinition.phaseFunctions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex,
                                                                                     std::uint16_t sourceExpressionIndex) {
    ensureHasSize(rigDefinition.phaseFunctions, functionIndex + 1ul);
    rigDefinition.phaseFunctions[functionIndex].sourceExpressionIndex = sourceExpressionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex,
                                                                                     std::uint16_t sourceExpressionPhase) {
    ensureHasSize(rigDefinition.phaseFunctions, functionIndex + 1ul);
    rigDefinition.phaseFunctions[functionIndex].sourceExpressionPhase = sourceExpressionPhase;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearExpressions() {
    rigDefinition.expressions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionName(std::uint16_t expressionIndex, const char* name) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionType(std::uint16_t expressionIndex, ExpressionType type) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].type = type;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionExportedToRig(std::uint16_t expressionIndex, bool isExported) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].exportedToRig = isExported;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionPhaseCount(std::uint16_t expressionIndex, std::uint16_t phaseCount) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].phaseCount = phaseCount;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionControlIndex(std::uint16_t expressionIndex, std::uint16_t controlIndex) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].controlIndex = controlIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionMeshIndices(std::uint16_t expressionIndex,
                                                              const std::uint16_t* meshIndices,
                                                              std::uint16_t count) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].meshIndices.assign(meshIndices, meshIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionMeshDeformationTypes(std::uint16_t expressionIndex,
                                                                       const DeformationType* deformationTypes,
                                                                       std::uint16_t count) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].deformationTypes.assign(deformationTypes, deformationTypes + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionAnimatedMapIndices(std::uint16_t expressionIndex,
                                                                     const std::uint16_t* animatedMapIndices,
                                                                     std::uint16_t count) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].animatedMapIndices.assign(animatedMapIndices, animatedMapIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionFunctionIndex(std::uint16_t expressionIndex, std::uint16_t functionIndex) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].functionIndex = functionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionFunctionType(std::uint16_t expressionIndex, ExpressionFunctionType type) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].functionType = type;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setExpressionRegionIndices(std::uint16_t expressionIndex,
                                                                const std::uint16_t* regionIndices,
                                                                std::uint16_t count) {
    ensureHasSize(rigDefinition.expressions, expressionIndex + 1ul, memRes);
    rigDefinition.expressions[expressionIndex].regionIndices.assign(regionIndices, regionIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearPSDDefinitions() {
    rigDefinition.psdDefinitions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDDefinitionName(std::uint16_t psdDefinitionIndex, const char* name) {
    ensureHasSize(rigDefinition.psdDefinitions, psdDefinitionIndex + 1ul, memRes);
    rigDefinition.psdDefinitions[psdDefinitionIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDDefinitionLayer(std::uint16_t psdDefinitionIndex, std::uint16_t layer) {
    ensureHasSize(rigDefinition.psdDefinitions, psdDefinitionIndex + 1ul, memRes);
    rigDefinition.psdDefinitions[psdDefinitionIndex].layer = layer;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex,
                                                                            std::uint16_t complexExpressionIndex) {
    ensureHasSize(rigDefinition.psdDefinitions, psdDefinitionIndex + 1ul, memRes);
    rigDefinition.psdDefinitions[psdDefinitionIndex].complexExpressionIndex = complexExpressionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex,
                                                                           std::uint16_t targetExpressionIndex) {
    ensureHasSize(rigDefinition.psdDefinitions, psdDefinitionIndex + 1ul, memRes);
    rigDefinition.psdDefinitions[psdDefinitionIndex].targetExpressionIndex = targetExpressionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex,
                                                                               std::uint16_t correctiveExpressionIndex) {
    ensureHasSize(rigDefinition.psdDefinitions, psdDefinitionIndex + 1ul, memRes);
    rigDefinition.psdDefinitions[psdDefinitionIndex].correctiveExpressionIndex = correctiveExpressionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearPSDNets() {
    rigDefinition.psdNets.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDNetName(std::uint16_t psdNetIndex, const char* name) {
    ensureHasSize(rigDefinition.psdNets, psdNetIndex + 1ul, memRes);
    rigDefinition.psdNets[psdNetIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDNetInputExpressionIndices(std::uint16_t psdNetIndex,
                                                                     const std::uint16_t* inputIndices,
                                                                     std::uint16_t count) {
    ensureHasSize(rigDefinition.psdNets, psdNetIndex + 1ul, memRes);
    rigDefinition.psdNets[psdNetIndex].inputExpressionIndices.assign(inputIndices, inputIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex, std::uint16_t outputIndex) {
    ensureHasSize(rigDefinition.psdNets, psdNetIndex + 1ul, memRes);
    rigDefinition.psdNets[psdNetIndex].outputExpressionIndex = outputIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDNetValues(std::uint16_t psdNetIndex, const float* values, std::uint16_t count) {
    ensureHasSize(rigDefinition.psdNets, psdNetIndex + 1ul, memRes);
    rigDefinition.psdNets[psdNetIndex].values.assign(values, values + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex, std::uint16_t psdDefinitionIndex) {
    ensureHasSize(rigDefinition.psdNets, psdNetIndex + 1ul, memRes);
    rigDefinition.psdNets[psdNetIndex].psdDefinitionIndex = psdDefinitionIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearLODs() {
    rigDefinition.lods.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setLODPSDNetIndices(std::uint16_t lod,
                                                         const std::uint16_t* psdNetIndices,
                                                         std::uint16_t count) {
    ensureHasSize(rigDefinition.lods, lod + 1ul, memRes);
    rigDefinition.lods[lod].psdNetIndices.assign(psdNetIndices, psdNetIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setLODJointIndices(std::uint16_t lod,
                                                        const std::uint16_t* jointIndices,
                                                        std::uint16_t count) {
    ensureHasSize(rigDefinition.lods, lod + 1ul, memRes);
    rigDefinition.lods[lod].jointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setLODBlendShapeChannelIndices(std::uint16_t lod,
                                                                    const std::uint16_t* blendShapeChannelIndices,
                                                                    std::uint16_t count) {
    ensureHasSize(rigDefinition.lods, lod + 1ul, memRes);
    rigDefinition.lods[lod].blendShapeChannelIndices.assign(blendShapeChannelIndices, blendShapeChannelIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setLODAnimatedMapChannelIndices(std::uint16_t lod,
                                                                     const std::uint16_t* animatedMapChannelIndices,
                                                                     std::uint16_t count) {
    ensureHasSize(rigDefinition.lods, lod + 1ul, memRes);
    rigDefinition.lods[lod].animatedMapChannelIndices.assign(animatedMapChannelIndices, animatedMapChannelIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setLODMeshIndices(std::uint16_t lod, const std::uint16_t* meshIndices, std::uint16_t count) {
    ensureHasSize(rigDefinition.lods, lod + 1ul, memRes);
    rigDefinition.lods[lod].meshIndices.assign(meshIndices, meshIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearMixRegions() {
    rigDefinition.mixRegions.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMixRegionName(std::uint16_t mixRegionIndex, const char* name) {
    ensureHasSize(rigDefinition.mixRegions, mixRegionIndex + 1ul, memRes);
    rigDefinition.mixRegions[mixRegionIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMixRegionJointIndices(std::uint16_t mixRegionIndex,
                                                              const std::uint16_t* jointIndices,
                                                              std::uint16_t count) {
    ensureHasSize(rigDefinition.mixRegions, mixRegionIndex + 1ul, memRes);
    rigDefinition.mixRegions[mixRegionIndex].jointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMixRegionJointWeights(std::uint16_t mixRegionIndex,
                                                              const float* jointWeights,
                                                              std::uint16_t count) {
    ensureHasSize(rigDefinition.mixRegions, mixRegionIndex + 1ul, memRes);
    rigDefinition.mixRegions[mixRegionIndex].jointWeights.assign(jointWeights, jointWeights + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setMixRegionSplitMapIndices(std::uint16_t mixRegionIndex,
                                                                 const std::uint16_t* splitMapIndices,
                                                                 std::uint16_t count) {
    ensureHasSize(rigDefinition.mixRegions, mixRegionIndex + 1ul, memRes);
    rigDefinition.mixRegions[mixRegionIndex].splitMapIndices.assign(splitMapIndices, splitMapIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSymmetryJointMappings(const std::uint16_t* jointMapping, std::uint16_t count) {
    rigDefinition.symmetryJoint.jointMapping.assign(jointMapping, jointMapping + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSymmetryJointSides(const SymmetrySide* jointSide, std::uint16_t count) {
    rigDefinition.symmetryJoint.jointSide.assign(jointSide, jointSide + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSymmetryMeshes() {
    rigDefinition.symmetryMeshes.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSymmetryMeshMeshIndex(std::uint16_t symmetryMeshIndex, std::uint16_t meshIndex) {
    ensureHasSize(rigDefinition.symmetryMeshes, symmetryMeshIndex + 1ul, memRes);
    rigDefinition.symmetryMeshes[symmetryMeshIndex].meshIndex = meshIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSymmetryMeshVertexMappings(std::uint16_t symmetryMeshIndex,
                                                                   const std::uint32_t* vertexMapping,
                                                                   std::uint32_t count) {
    ensureHasSize(rigDefinition.symmetryMeshes, symmetryMeshIndex + 1ul, memRes);
    rigDefinition.symmetryMeshes[symmetryMeshIndex].vertexMapping.assign(vertexMapping, vertexMapping + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSymmetryMeshVertexSides(std::uint16_t symmetryMeshIndex,
                                                                const SymmetrySide* vertexSide,
                                                                std::uint32_t count) {
    ensureHasSize(rigDefinition.symmetryMeshes, symmetryMeshIndex + 1ul, memRes);
    rigDefinition.symmetryMeshes[symmetryMeshIndex].vertexSide.assign(vertexSide, vertexSide + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearRBFSolvers() {
    rigDefinition.rbfSolvers.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverName(std::uint16_t solverIndex, const char* name) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverType(std::uint16_t solverIndex, RBFSolverType solverType) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].solverType = solverType;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverDistanceMethod(std::uint16_t solverIndex, RBFDistanceMethod distanceMethod) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].distanceMethod = distanceMethod;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverFunctionType(std::uint16_t solverIndex, RBFFunctionType functionType) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].functionType = functionType;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverInputJointIndices(std::uint16_t solverIndex,
                                                                   const std::uint16_t* jointIndices,
                                                                   std::uint16_t count) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].inputJointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverInputJointAttributes(std::uint16_t solverIndex,
                                                                      const JointAttributeType* jointAttributes,
                                                                      std::uint16_t count) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].inputJointAttributes.assign(jointAttributes, jointAttributes + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverInputJointAttributeRepresentations(
    std::uint16_t solverIndex,
    const JointAttributeRepresentation* jointAttributeRepresentations,
    std::uint16_t count) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].inputJointAttributeRepresentations.assign(jointAttributeRepresentations,
                                                                                    jointAttributeRepresentations + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFSolverOutputPoseIndices(std::uint16_t solverIndex,
                                                                   const std::uint16_t* poseIndices,
                                                                   std::uint16_t count) {
    ensureHasSize(rigDefinition.rbfSolvers, solverIndex + 1ul, memRes);
    rigDefinition.rbfSolvers[solverIndex].outputPoseIndices.assign(poseIndices, poseIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearRBFPoses() {
    rigDefinition.rbfPoses.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFPoseName(std::uint16_t poseIndex, const char* name) {
    ensureHasSize(rigDefinition.rbfPoses, poseIndex + 1ul, memRes);
    rigDefinition.rbfPoses[poseIndex].name = name;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFPoseInputRawControlIndices(std::uint16_t poseIndex,
                                                                      const std::uint16_t* rawControlIndices,
                                                                      std::uint16_t count) {
    ensureHasSize(rigDefinition.rbfPoses, poseIndex + 1ul, memRes);
    rigDefinition.rbfPoses[poseIndex].inputRawControlIndices.assign(rawControlIndices, rawControlIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setRBFPoseOutputExpressionIndices(std::uint16_t poseIndex,
                                                                       const std::uint16_t* expressionIndices,
                                                                       std::uint16_t count) {
    ensureHasSize(rigDefinition.rbfPoses, poseIndex + 1ul, memRes);
    rigDefinition.rbfPoses[poseIndex].outputExpressionIndices.assign(expressionIndices, expressionIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearTwists() {
    rigDefinition.twists.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTwistInputJointIndices(std::uint16_t twistIndex,
                                                               const std::uint16_t* jointIndices,
                                                               std::uint16_t count) {
    ensureHasSize(rigDefinition.twists, twistIndex + 1ul, memRes);
    rigDefinition.twists[twistIndex].inputJointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setTwistOutputJointIndices(std::uint16_t twistIndex,
                                                                const std::uint16_t* jointIndices,
                                                                std::uint16_t count) {
    ensureHasSize(rigDefinition.twists, twistIndex + 1ul, memRes);
    rigDefinition.twists[twistIndex].outputJointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSwings() {
    rigDefinition.swings.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSwingInputJointIndices(std::uint16_t swingIndex,
                                                               const std::uint16_t* jointIndices,
                                                               std::uint16_t count) {
    ensureHasSize(rigDefinition.swings, swingIndex + 1ul, memRes);
    rigDefinition.swings[swingIndex].inputJointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSwingOutputJointIndices(std::uint16_t swingIndex,
                                                                const std::uint16_t* jointIndices,
                                                                std::uint16_t count) {
    ensureHasSize(rigDefinition.swings, swingIndex + 1ul, memRes);
    rigDefinition.swings[swingIndex].outputJointIndices.assign(jointIndices, jointIndices + count);
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSkinTransfers() {
    rigDefinition.skinTransfers.clear();
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) {
    ensureHasSize(rigDefinition.skinTransfers, skinTransferIndex + 1ul, memRes);
    rigDefinition.skinTransfers[skinTransferIndex].geometryMeshIndex = meshIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) {
    ensureHasSize(rigDefinition.skinTransfers, skinTransferIndex + 1ul, memRes);
    rigDefinition.skinTransfers[skinTransferIndex].targetMeshIndex = meshIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex, std::uint16_t meshIndex) {
    ensureHasSize(rigDefinition.skinTransfers, skinTransferIndex + 1ul, memRes);
    rigDefinition.skinTransfers[skinTransferIndex].sourceMeshIndex = meshIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::clearSkinTransferMappings(std::uint16_t skinTransferIndex) {
    if (static_cast<std::size_t>(skinTransferIndex) < rigDefinition.skinTransfers.size()) {
        rigDefinition.skinTransfers[skinTransferIndex].mappings.clear();
    }
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex,
                                                                     std::uint16_t mappingIndex,
                                                                     std::uint16_t jointIndex) {
    ensureHasSize(rigDefinition.skinTransfers, skinTransferIndex + 1ul, memRes);
    ensureHasSize(rigDefinition.skinTransfers[skinTransferIndex].mappings, mappingIndex + 1ul, memRes);
    rigDefinition.skinTransfers[skinTransferIndex].mappings[mappingIndex].targetJointIndex = jointIndex;
}

template<class TWriterBase>
inline void WriterImpl<TWriterBase>::setSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex,
                                                                       std::uint16_t mappingIndex,
                                                                       const std::uint16_t* jointIndices,
                                                                       std::uint16_t count) {
    ensureHasSize(rigDefinition.skinTransfers, skinTransferIndex + 1ul, memRes);
    ensureHasSize(rigDefinition.skinTransfers[skinTransferIndex].mappings, mappingIndex + 1ul, memRes);
    rigDefinition.skinTransfers[skinTransferIndex].mappings[mappingIndex].sourceJointIndices.assign(jointIndices,
                                                                                                    jointIndices + count);
}

#ifdef _MSC_VER
    #pragma warning(pop)
#endif

}  // namespace rdf
