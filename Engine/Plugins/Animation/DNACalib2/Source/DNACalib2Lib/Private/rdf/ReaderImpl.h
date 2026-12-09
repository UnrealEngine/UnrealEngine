// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/BaseImpl.h"
#include "rdf/CachedCalculatedData.h"
#include "rdf/TypeDefs.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <limits>
#include <tuple>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

template<class TReaderBase>
class ReaderImpl : public TReaderBase, public virtual BaseImpl {
public:
    using ReaderInterface = TReaderBase;

public:
    explicit ReaderImpl(MemoryResource* memRes_);

    // DescriptorReader methods
    TranslationUnit getTranslationUnit() const override;
    RotationUnit getRotationUnit() const override;
    CoordinateSystem getCoordinateSystem() const override;
    RotationSequence getRotationSequence() const override;
    RotationSign getRotationSign() const override;
    FaceWindingOrder getFaceWindingOrder() const override;
    StringView getDBComplexity() const override;
    StringView getDBName() const override;

    // ControlReader methods
    std::uint16_t getGUIControlCount() const override;
    StringView getGUIControlName(std::uint16_t guiControlIndex) const override;
    float getGUIControlFromValue(std::uint16_t guiControlIndex) const override;
    float getGUIControlToValue(std::uint16_t guiControlIndex) const override;
    std::uint16_t getControlCount() const override;
    StringView getControlName(std::uint16_t controlIndex) const override;
    ControlType getControlType(std::uint16_t controlIndex) const override;
    bool getControlExportedToRig(std::uint16_t controlIndex) const override;
    float getControlFromValue(std::uint16_t controlIndex) const override;
    float getControlToValue(std::uint16_t controlIndex) const override;
    std::uint16_t getGUIToRawCount() const override;
    std::uint16_t getGUIToRawInputIndex(std::uint16_t mappingIndex) const override;
    std::uint16_t getGUIToRawOutputIndex(std::uint16_t mappingIndex) const override;
    float getGUIToRawFromValue(std::uint16_t mappingIndex) const override;
    float getGUIToRawToValue(std::uint16_t mappingIndex) const override;
    float getGUIToRawSlopeValue(std::uint16_t mappingIndex) const override;
    float getGUIToRawCutValue(std::uint16_t mappingIndex) const override;

    // JointReader methods
    std::uint16_t getJointCount() const override;
    StringView getJointName(std::uint16_t jointIndex) const override;
    Vector3 getJointColor(std::uint16_t jointIndex) const override;
    float getJointRadius(std::uint16_t jointIndex) const override;
    ConstArrayView<std::uint16_t> getJointHierarchy() const override;

    // JointGroupReader methods
    std::uint16_t getJointGroupCount() const override;
    StringView getJointGroupName(std::uint16_t jointGroupIndex) const override;
    ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override;

    // DNAJointGroupReader methods
    std::uint16_t getDNAJointGroupCount() const override;
    StringView getDNAJointGroupName(std::uint16_t dnaJointGroupIndex) const override;
    ConstArrayView<std::uint16_t> getDNAJointGroupJointIndices(std::uint16_t dnaJointGroupIndex) const override;

    // RegionReader methods
    std::uint16_t getRegionCount() const override;
    StringView getRegionName(std::uint16_t regionIndex) const override;
    ConstArrayView<std::uint16_t> getRegionJointIndices(std::uint16_t regionIndex) const override;

    // TextureMaskReader methods
    std::uint16_t getTextureMaskCount() const override;
    StringView getTextureMaskName(std::uint16_t textureMaskIndex) const override;

    // TextureMapTypeReader methods
    std::uint16_t getTextureMapTypeCount() const override;
    StringView getTextureMapTypeName(std::uint16_t textureMapTypeIndex) const override;

    // TextureMapReader methods
    std::uint16_t getTextureMapCount() const override;
    StringView getTextureMapName(std::uint16_t textureMapIndex) const override;
    std::uint16_t getTextureMapTypeIndex(std::uint16_t textureMapIndex) const override;
    bool getTextureMapBase(std::uint16_t textureMapIndex) const override;

    // ShaderReader methods
    std::uint16_t getShaderCount() const override;
    StringView getShaderName(std::uint16_t shaderIndex) const override;
    ShaderType getShaderType(std::uint16_t shaderIndex) const override;
    ConstArrayView<std::uint16_t> getShaderParameterIndices(std::uint16_t shaderIndex) const override;
    ConstArrayView<std::uint16_t> getShaderInputIndices(std::uint16_t shaderIndex) const override;
    std::uint16_t getShaderParameterCount() const override;
    StringView getShaderParameterName(std::uint16_t shaderParamIndex) const override;
    float getShaderParameterValue(std::uint16_t shaderParamIndex) const override;
    std::uint16_t getShaderInputCount() const override;
    StringView getShaderInputName(std::uint16_t shaderInputIndex) const override;
    std::uint16_t getShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex) const override;

    // MeshReader methods
    std::uint16_t getMeshCount() const override;
    StringView getMeshName(std::uint16_t meshIndex) const override;
    std::uint16_t getMeshShaderIndex(std::uint16_t meshIndex) const override;
    bool getMeshExportedToRig(std::uint16_t meshIndex) const override;
    std::uint32_t getMeshVertexCount(std::uint16_t meshIndex) const override;
    std::uint32_t getMeshUVCount(std::uint16_t meshIndex) const override;
    std::uint32_t getMeshFaceCount(std::uint16_t meshIndex) const override;
    ConstArrayView<std::uint32_t> getMeshFaceVertexIndices(std::uint16_t meshIndex, std::uint32_t faceIndex) const override;
    std::uint16_t getMeshMaximumInfluencePerVertex(std::uint16_t meshIndex) const override;
    std::uint16_t getMeshBlendShapeChannelCount(std::uint16_t meshIndex) const override;

    // AnimatedMapReader methods
    std::uint16_t getAnimatedMapCount() const override;
    std::uint16_t getAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex) const override;
    ConstArrayView<std::uint16_t> getAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex) const override;

    // SplitJointsReader methods
    std::uint16_t getSplitJointsCount() const override;
    std::uint16_t getSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex) const override;
    float getSplitJointsMultiplier(std::uint16_t splitJointsIndex) const override;
    Vector3 getSplitJointsRotation(std::uint16_t splitJointsIndex) const override;

    // SplitMapReader methods
    std::uint16_t getSplitMapCount() const override;
    StringView getSplitMapName(std::uint16_t splitMapIndex) const override;
    std::uint16_t getSplitMapMeshIndex(std::uint16_t splitMapIndex) const override;
    ConstArrayView<float> getSplitMapWeights(std::uint16_t splitMapIndex) const override;

    // SplitExpressionFunctionReader methods
    std::uint16_t getSplitExpressionFunctionCount() const override;
    std::uint16_t getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override;
    ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex) const override;
    ConstArrayView<std::uint16_t> getSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex) const override;

    // SubtractExpressionFunctionReader methods
    std::uint16_t getSubtractExpressionFunctionCount() const override;
    std::uint16_t getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex) const override;
    std::uint16_t getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex) const override;
    float getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex) const override;
    float getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex) const override;

    // SumExpressionFunctionReader methods
    std::uint16_t getSumExpressionFunctionCount() const override;
    ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex) const override;
    ConstArrayView<float> getSumExpressionFunctionMultipliers(std::uint16_t functionIndex) const override;
    ConstArrayView<std::uint16_t> getSumExpressionFunctionExpressionIndicesWithCorrectives(
        std::uint16_t functionIndex) const override;
    ConstArrayView<float> getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t functionIndex) const override;

    // PhaseExpressionFunctionReader methods
    std::uint16_t getPhaseExpressionFunctionCount() const override;
    std::uint16_t getPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const override;
    std::uint16_t getPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex) const override;

    // ExpressionReader methods
    std::uint16_t getExpressionCount() const override;
    StringView getExpressionName(std::uint16_t expressionIndex) const override;
    ExpressionType getExpressionType(std::uint16_t expressionIndex) const override;
    bool getExpressionExportedToRig(std::uint16_t expressionIndex) const override;
    std::uint16_t getExpressionPhaseCount(std::uint16_t expressionIndex) const override;
    std::uint16_t getExpressionControlIndex(std::uint16_t expressionIndex) const override;
    ConstArrayView<std::uint16_t> getExpressionMeshIndices(std::uint16_t expressionIndex) const override;
    ConstArrayView<DeformationType> getExpressionMeshDeformationTypes(std::uint16_t expressionIndex) const override;
    ConstArrayView<std::uint16_t> getExpressionAnimatedMapIndices(std::uint16_t expressionIndex) const override;
    std::uint16_t getExpressionFunctionIndex(std::uint16_t expressionIndex) const override;
    ExpressionFunctionType getExpressionFunctionType(std::uint16_t expressionIndex) const override;
    ConstArrayView<std::uint16_t> getExpressionRegionIndices(std::uint16_t expressionIndex) const override;
    ConstArrayView<std::uint16_t> getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const override;

    // PSDDefinitionReader methods
    std::uint16_t getPSDDefinitionCount() const override;
    StringView getPSDDefinitionName(std::uint16_t psdDefinitionIndex) const override;
    std::uint16_t getPSDDefinitionLayer(std::uint16_t psdDefinitionIndex) const override;
    std::uint16_t getPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex) const override;
    std::uint16_t getPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex) const override;
    std::uint16_t getPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex) const override;

    // PSDNetReader methods
    std::uint16_t getPSDNetCount() const override;
    StringView getPSDNetName(std::uint16_t psdNetIndex) const override;
    ConstArrayView<std::uint16_t> getPSDNetInputExpressionIndices(std::uint16_t psdNetIndex) const override;
    std::uint16_t getPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex) const override;
    ConstArrayView<float> getPSDNetValues(std::uint16_t psdNetIndex) const override;
    std::uint16_t getPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex) const override;

    // LODReader methods
    std::uint16_t getLODCount() const override;
    ConstArrayView<std::uint16_t> getLODPSDNetIndices(std::uint16_t lod) const override;
    ConstArrayView<std::uint16_t> getLODJointIndices(std::uint16_t lod) const override;
    ConstArrayView<std::uint16_t> getLODBlendShapeChannelIndices(std::uint16_t lod) const override;
    ConstArrayView<std::uint16_t> getLODAnimatedMapChannelIndices(std::uint16_t lod) const override;
    ConstArrayView<std::uint16_t> getLODMeshIndices(std::uint16_t lod) const override;

    // MixRegionReader methods
    std::uint16_t getMixRegionCount() const override;
    StringView getMixRegionName(std::uint16_t mixRegionIndex) const override;
    ConstArrayView<std::uint16_t> getMixRegionJointIndices(std::uint16_t mixRegionIndex) const override;
    ConstArrayView<float> getMixRegionJointWeights(std::uint16_t mixRegionIndex) const override;
    ConstArrayView<std::uint16_t> getMixRegionSplitMapIndices(std::uint16_t mixRegionIndex) const override;

    // SymmetryReader methods
    ConstArrayView<std::uint16_t> getSymmetryJointMappings() const override;
    ConstArrayView<SymmetrySide> getSymmetryJointSides() const override;
    std::uint16_t getSymmetryMeshCount() const override;
    std::uint16_t getSymmetryMeshMeshIndex(std::uint16_t symmetryMeshIndex) const override;
    ConstArrayView<std::uint32_t> getSymmetryMeshVertexMappings(std::uint16_t symmetryMeshIndex) const override;
    ConstArrayView<SymmetrySide> getSymmetryMeshVertexSides(std::uint16_t symmetryMeshIndex) const override;

    // RBFSolverReader methods
    std::uint16_t getRBFSolverCount() const override;
    StringView getRBFSolverName(std::uint16_t solverIndex) const override;
    RBFSolverType getRBFSolverType(std::uint16_t solverIndex) const override;
    RBFDistanceMethod getRBFSolverDistanceMethod(std::uint16_t solverIndex) const override;
    RBFFunctionType getRBFSolverFunctionType(std::uint16_t solverIndex) const override;
    ConstArrayView<std::uint16_t> getRBFSolverInputJointIndices(std::uint16_t solverIndex) const override;
    ConstArrayView<JointAttributeType> getRBFSolverInputJointAttributes(std::uint16_t solverIndex) const override;
    ConstArrayView<JointAttributeRepresentation> getRBFSolverInputJointAttributeRepresentations(
        std::uint16_t solverIndex) const override;
    ConstArrayView<std::uint16_t> getRBFSolverOutputPoseIndices(std::uint16_t solverIndex) const override;

    // RBFPoseReader methods
    std::uint16_t getRBFPoseCount() const override;
    StringView getRBFPoseName(std::uint16_t poseIndex) const override;
    ConstArrayView<std::uint16_t> getRBFPoseInputRawControlIndices(std::uint16_t poseIndex) const override;
    ConstArrayView<std::uint16_t> getRBFPoseOutputExpressionIndices(std::uint16_t poseIndex) const override;

    // TwistReader methods
    std::uint16_t getTwistCount() const override;
    ConstArrayView<std::uint16_t> getTwistInputJointIndices(std::uint16_t twistIndex) const override;
    ConstArrayView<std::uint16_t> getTwistOutputJointIndices(std::uint16_t twistIndex) const override;

    // SwingReader methods
    std::uint16_t getSwingCount() const override;
    ConstArrayView<std::uint16_t> getSwingInputJointIndices(std::uint16_t swingIndex) const override;
    ConstArrayView<std::uint16_t> getSwingOutputJointIndices(std::uint16_t swingIndex) const override;

    // SkinTransferReader methods
    std::uint16_t getSkinTransferCount() const override;
    std::uint16_t getSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex) const override;
    std::uint16_t getSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex) const override;
    std::uint16_t getSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex) const override;
    std::uint16_t getSkinTransferMappingCount(std::uint16_t skinTransferIndex) const override;
    std::uint16_t getSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex, std::uint16_t mappingIndex) const override;
    ConstArrayView<std::uint16_t> getSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex,
                                                                    std::uint16_t mappingIndex) const override;

protected:
    mutable CachedCalculatedData<TReaderBase> cache;
};

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4589)
#endif
template<class TReaderBase>
inline ReaderImpl<TReaderBase>::ReaderImpl(MemoryResource* memRes_) :
    BaseImpl{memRes_},
    cache{memRes_} {
}

#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4505)
#endif

template<class TReaderBase>
inline TranslationUnit ReaderImpl<TReaderBase>::getTranslationUnit() const {
    return rigDefinition.descriptor.translationUnit;
}

template<class TReaderBase>
inline RotationUnit ReaderImpl<TReaderBase>::getRotationUnit() const {
    return rigDefinition.descriptor.rotationUnit;
}

template<class TReaderBase>
inline CoordinateSystem ReaderImpl<TReaderBase>::getCoordinateSystem() const {
    const Direction xAxis = rigDefinition.descriptor.xAxis;
    const Direction yAxis = rigDefinition.descriptor.yAxis;
    const Direction zAxis = rigDefinition.descriptor.zAxis;
    return {xAxis, yAxis, zAxis};
}

template<class TReaderBase>
inline RotationSequence ReaderImpl<TReaderBase>::getRotationSequence() const {
    return rigDefinition.descriptor.rotationSequence;
}

template<class TReaderBase>
inline RotationSign ReaderImpl<TReaderBase>::getRotationSign() const {
    return {rigDefinition.descriptor.rotationSignX,
            rigDefinition.descriptor.rotationSignY,
            rigDefinition.descriptor.rotationSignZ};
}

template<class TReaderBase>
inline FaceWindingOrder ReaderImpl<TReaderBase>::getFaceWindingOrder() const {
    return rigDefinition.descriptor.faceWindingOrder;
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getDBComplexity() const {
    const auto& name = rigDefinition.descriptor.dbComplexity;
    return {name.data(), name.size()};
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getDBName() const {
    const auto& name = rigDefinition.descriptor.dbName;
    return {name.data(), name.size()};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getGUIControlCount() const {
    return static_cast<std::uint16_t>(rigDefinition.guiControls.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getGUIControlName(std::uint16_t guiControlIndex) const {
    if (guiControlIndex < getGUIControlCount()) {
        const auto& name = rigDefinition.guiControls[guiControlIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getGUIControlFromValue(std::uint16_t guiControlIndex) const {
    if (guiControlIndex < getGUIControlCount()) {
        return rigDefinition.guiControls[guiControlIndex].fromValue;
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getGUIControlToValue(std::uint16_t guiControlIndex) const {
    if (guiControlIndex < getGUIControlCount()) {
        return rigDefinition.guiControls[guiControlIndex].toValue;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getControlCount() const {
    return static_cast<std::uint16_t>(rigDefinition.controls.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getControlName(std::uint16_t controlIndex) const {
    if (controlIndex < getControlCount()) {
        const auto& name = rigDefinition.controls[controlIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ControlType ReaderImpl<TReaderBase>::getControlType(std::uint16_t controlIndex) const {
    if (controlIndex < getControlCount()) {
        return rigDefinition.controls[controlIndex].type;
    }
    return ControlType::Unspecified;
}

template<class TReaderBase>
inline bool ReaderImpl<TReaderBase>::getControlExportedToRig(std::uint16_t controlIndex) const {
    if (controlIndex < getControlCount()) {
        return rigDefinition.controls[controlIndex].isExportedToRig;
    }
    return false;
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getControlFromValue(std::uint16_t controlIndex) const {
    if (controlIndex < getControlCount()) {
        return rigDefinition.controls[controlIndex].fromValue;
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getControlToValue(std::uint16_t controlIndex) const {
    if (controlIndex < getControlCount()) {
        return rigDefinition.controls[controlIndex].toValue;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getGUIToRawCount() const {
    return static_cast<std::uint16_t>(rigDefinition.guiToRawMappings.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getGUIToRawInputIndex(std::uint16_t mappingIndex) const {
    if (mappingIndex < getGUIToRawCount()) {
        return rigDefinition.guiToRawMappings[mappingIndex].inputIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getGUIToRawOutputIndex(std::uint16_t mappingIndex) const {
    if (mappingIndex < getGUIToRawCount()) {
        return rigDefinition.guiToRawMappings[mappingIndex].outputIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getGUIToRawFromValue(std::uint16_t mappingIndex) const {
    if (mappingIndex < getGUIToRawCount()) {
        return rigDefinition.guiToRawMappings[mappingIndex].fromValue;
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getGUIToRawToValue(std::uint16_t mappingIndex) const {
    if (mappingIndex < getGUIToRawCount()) {
        return rigDefinition.guiToRawMappings[mappingIndex].toValue;
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getGUIToRawSlopeValue(std::uint16_t mappingIndex) const {
    if (mappingIndex < getGUIToRawCount()) {
        return rigDefinition.guiToRawMappings[mappingIndex].slopeValue;
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getGUIToRawCutValue(std::uint16_t mappingIndex) const {
    if (mappingIndex < getGUIToRawCount()) {
        return rigDefinition.guiToRawMappings[mappingIndex].cutValue;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getJointCount() const {
    return static_cast<std::uint16_t>(rigDefinition.joints.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getJointName(std::uint16_t jointIndex) const {
    if (jointIndex < getJointCount()) {
        const auto& name = rigDefinition.joints[jointIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline Vector3 ReaderImpl<TReaderBase>::getJointColor(std::uint16_t jointIndex) const {
    if (jointIndex < getJointCount()) {
        const auto& joint = rigDefinition.joints[jointIndex];
        return {joint.colorR, joint.colorG, joint.colorB};
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getJointRadius(std::uint16_t jointIndex) const {
    if (jointIndex < getJointCount()) {
        return rigDefinition.joints[jointIndex].radius;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getJointHierarchy() const {
    return {rigDefinition.jointHierarchy.data(), rigDefinition.jointHierarchy.size()};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getJointGroupCount() const {
    return static_cast<std::uint16_t>(rigDefinition.jointGroups.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getJointGroupName(std::uint16_t jointGroupIndex) const {
    if (jointGroupIndex < getJointGroupCount()) {
        const auto& name = rigDefinition.jointGroups[jointGroupIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getJointGroupJointIndices(std::uint16_t jointGroupIndex) const {
    if (jointGroupIndex < getJointGroupCount()) {
        const auto& jointIndices = rigDefinition.jointGroups[jointGroupIndex].jointIndices;
        return {jointIndices.data(), jointIndices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getDNAJointGroupCount() const {
    if ((cache.dnaJointGroupNames.size() == static_cast<std::uint16_t>(0)) ||
        (cache.dnaJointGroupJointIndices.size() == static_cast<std::uint16_t>(0))) {
        cache.populateDNAJointGroups(this);
    }
    return static_cast<std::uint16_t>(cache.dnaJointGroupNames.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getDNAJointGroupName(std::uint16_t dnaJointGroupIndex) const {
    if (dnaJointGroupIndex < getDNAJointGroupCount()) {
        const auto& name = cache.dnaJointGroupNames[dnaJointGroupIndex];
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getDNAJointGroupJointIndices(std::uint16_t dnaJointGroupIndex) const {
    if (dnaJointGroupIndex < getDNAJointGroupCount()) {
        if (dnaJointGroupIndex < cache.dnaJointGroupJointIndices.size()) {
            const auto& jointIndices = cache.dnaJointGroupJointIndices[dnaJointGroupIndex];
            return {jointIndices.data(), jointIndices.size()};
        }
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getRegionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.regions.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getRegionName(std::uint16_t regionIndex) const {
    if (regionIndex < getRegionCount()) {
        const auto& name = rigDefinition.regions[regionIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getRegionJointIndices(std::uint16_t regionIndex) const {
    if (regionIndex < getRegionCount()) {
        const auto& jointIndices = rigDefinition.regions[regionIndex].jointIndices;
        return {jointIndices.data(), jointIndices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getTextureMaskCount() const {
    return static_cast<std::uint16_t>(rigDefinition.textureMaskNames.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getTextureMaskName(std::uint16_t textureMaskIndex) const {
    if (textureMaskIndex < getTextureMaskCount()) {
        return {rigDefinition.textureMaskNames[textureMaskIndex].data(), rigDefinition.textureMaskNames[textureMaskIndex].size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getTextureMapTypeCount() const {
    return static_cast<std::uint16_t>(rigDefinition.textureMapTypeNames.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getTextureMapTypeName(std::uint16_t textureMapTypeIndex) const {
    if (textureMapTypeIndex < getTextureMapTypeCount()) {
        return {rigDefinition.textureMapTypeNames[textureMapTypeIndex].data(),
                rigDefinition.textureMapTypeNames[textureMapTypeIndex].size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getTextureMapCount() const {
    return static_cast<std::uint16_t>(rigDefinition.textureMaps.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getTextureMapName(std::uint16_t textureMapIndex) const {
    if (textureMapIndex < getTextureMapCount()) {
        const auto& name = rigDefinition.textureMaps[textureMapIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getTextureMapTypeIndex(std::uint16_t textureMapIndex) const {
    if (textureMapIndex < getTextureMapCount()) {
        return rigDefinition.textureMaps[textureMapIndex].textureMapTypeIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline bool ReaderImpl<TReaderBase>::getTextureMapBase(std::uint16_t textureMapIndex) const {
    if (textureMapIndex < getTextureMapCount()) {
        return rigDefinition.textureMaps[textureMapIndex].isBase;
    }
    return false;
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getShaderCount() const {
    return static_cast<std::uint16_t>(rigDefinition.shaders.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getShaderName(std::uint16_t shaderIndex) const {
    if (shaderIndex < getShaderCount()) {
        const auto& name = rigDefinition.shaders[shaderIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ShaderType ReaderImpl<TReaderBase>::getShaderType(std::uint16_t shaderIndex) const {
    if (shaderIndex < getShaderCount()) {
        return rigDefinition.shaders[shaderIndex].type;
    }
    return ShaderType::Unspecified;
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getShaderParameterIndices(std::uint16_t shaderIndex) const {
    if (shaderIndex < getShaderCount()) {
        return rigDefinition.shaders[shaderIndex].paramIndices;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getShaderInputIndices(std::uint16_t shaderIndex) const {
    if (shaderIndex < getShaderCount()) {
        return rigDefinition.shaders[shaderIndex].inputIndices;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getShaderParameterCount() const {
    return static_cast<std::uint16_t>(rigDefinition.shaderParams.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getShaderParameterName(std::uint16_t shaderParamIndex) const {
    if (shaderParamIndex < getShaderParameterCount()) {
        const auto& name = rigDefinition.shaderParams[shaderParamIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getShaderParameterValue(std::uint16_t shaderParamIndex) const {
    if (shaderParamIndex < getShaderParameterCount()) {
        return rigDefinition.shaderParams[shaderParamIndex].value;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getShaderInputCount() const {
    return static_cast<std::uint16_t>(rigDefinition.shaderInputs.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getShaderInputName(std::uint16_t shaderInputIndex) const {
    if (shaderInputIndex < getShaderInputCount()) {
        const auto& name = rigDefinition.shaderInputs[shaderInputIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getShaderInputTextureMapTypeIndex(std::uint16_t shaderInputIndex) const {
    if (shaderInputIndex < getShaderInputCount()) {
        return rigDefinition.shaderInputs[shaderInputIndex].textureMapTypeIndex;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getMeshCount() const {
    return static_cast<std::uint16_t>(rigDefinition.meshes.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getMeshName(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        const auto& name = rigDefinition.meshes[meshIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getMeshShaderIndex(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return rigDefinition.meshes[meshIndex].shaderIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline bool ReaderImpl<TReaderBase>::getMeshExportedToRig(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return rigDefinition.meshes[meshIndex].isExportedToRig;
    }
    return false;
}

template<class TReaderBase>
inline std::uint32_t ReaderImpl<TReaderBase>::getMeshVertexCount(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return rigDefinition.meshes[meshIndex].vertexCount;
    }
    return {};
}

template<class TReaderBase>
inline std::uint32_t ReaderImpl<TReaderBase>::getMeshUVCount(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return rigDefinition.meshes[meshIndex].uvCount;
    }
    return {};
}

template<class TReaderBase>
inline std::uint32_t ReaderImpl<TReaderBase>::getMeshFaceCount(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return static_cast<std::uint32_t>(rigDefinition.meshes[meshIndex].faces.size());
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint32_t> ReaderImpl<TReaderBase>::getMeshFaceVertexIndices(std::uint16_t meshIndex,
                                                                                       std::uint32_t faceIndex) const {
    if ((meshIndex < getMeshCount()) && (faceIndex < getMeshFaceCount(meshIndex))) {
        return rigDefinition.meshes[meshIndex].faces[faceIndex].vertexIndices;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getMeshMaximumInfluencePerVertex(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return rigDefinition.meshes[meshIndex].maxInfluencesPerVertex;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getMeshBlendShapeChannelCount(std::uint16_t meshIndex) const {
    if (meshIndex < getMeshCount()) {
        return rigDefinition.meshes[meshIndex].blendShapeChannelCount;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getAnimatedMapCount() const {
    return static_cast<std::uint16_t>(rigDefinition.animatedMaps.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getAnimatedMapTextureMapIndex(std::uint16_t animatedMapIndex) const {
    if (animatedMapIndex < getAnimatedMapCount()) {
        return rigDefinition.animatedMaps[animatedMapIndex].textureMapIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getAnimatedMapTextureMaskIndices(std::uint16_t animatedMapIndex) const {
    if (animatedMapIndex < getAnimatedMapCount()) {
        const auto& indices = rigDefinition.animatedMaps[animatedMapIndex].textureMaskIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSplitJointsCount() const {
    return static_cast<std::uint16_t>(rigDefinition.splitJoints.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSplitJointsJointGroupIndex(std::uint16_t splitJointsIndex) const {
    if (splitJointsIndex < getSplitJointsCount()) {
        return rigDefinition.splitJoints[splitJointsIndex].jointGroupIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getSplitJointsMultiplier(std::uint16_t splitJointsIndex) const {
    if (splitJointsIndex < getSplitJointsCount()) {
        return rigDefinition.splitJoints[splitJointsIndex].multiplier;
    }
    return {};
}

template<class TReaderBase>
inline Vector3 ReaderImpl<TReaderBase>::getSplitJointsRotation(std::uint16_t splitJointsIndex) const {
    if (splitJointsIndex < getSplitJointsCount()) {
        const auto& splitJoints = rigDefinition.splitJoints[splitJointsIndex];
        return {splitJoints.rotationX, splitJoints.rotationY, splitJoints.rotationZ};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSplitMapCount() const {
    return static_cast<std::uint16_t>(rigDefinition.splitMaps.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getSplitMapName(std::uint16_t splitMapIndex) const {
    if (splitMapIndex < getSplitMapCount()) {
        const auto& name = rigDefinition.splitMaps[splitMapIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSplitMapMeshIndex(std::uint16_t splitMapIndex) const {
    if (splitMapIndex < getSplitMapCount()) {
        return rigDefinition.splitMaps[splitMapIndex].meshIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline ConstArrayView<float> ReaderImpl<TReaderBase>::getSplitMapWeights(std::uint16_t splitMapIndex) const {
    if (splitMapIndex < getSplitMapCount()) {
        const auto& weights = rigDefinition.splitMaps[splitMapIndex].weights;
        return {weights.data(), weights.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSplitExpressionFunctionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.splitFunctions.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSplitExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const {
    if (functionIndex < getSplitExpressionFunctionCount()) {
        return rigDefinition.splitFunctions[functionIndex].sourceExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getSplitExpressionFunctionSplitMapIndices(std::uint16_t functionIndex) const {
    if (functionIndex < getSplitExpressionFunctionCount()) {
        const auto& splitMapIndices = rigDefinition.splitFunctions[functionIndex].splitMapIndices;
        return {splitMapIndices.data(), splitMapIndices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getSplitExpressionFunctionSplitJointsIndices(std::uint16_t functionIndex) const {
    if (functionIndex < getSplitExpressionFunctionCount()) {
        const auto& splitJointsIndices = rigDefinition.splitFunctions[functionIndex].splitJointsIndices;
        return {splitJointsIndices.data(), splitJointsIndices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSubtractExpressionFunctionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.subtractFunctions.size());
}

template<class TReaderBase>
inline std::uint16_t
ReaderImpl<TReaderBase>::getSubtractExpressionFunctionMinuendExpressionIndex(std::uint16_t functionIndex) const {
    if (functionIndex < getSubtractExpressionFunctionCount()) {
        return rigDefinition.subtractFunctions[functionIndex].minuendExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t
ReaderImpl<TReaderBase>::getSubtractExpressionFunctionSubtrahendExpressionIndex(std::uint16_t functionIndex) const {
    if (functionIndex < getSubtractExpressionFunctionCount()) {
        return rigDefinition.subtractFunctions[functionIndex].subtrahendExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getSubtractExpressionFunctionMinuendMultiplier(std::uint16_t functionIndex) const {
    if (functionIndex < getSubtractExpressionFunctionCount()) {
        return rigDefinition.subtractFunctions[functionIndex].minuendMultiplier;
    }
    return {};
}

template<class TReaderBase>
inline float ReaderImpl<TReaderBase>::getSubtractExpressionFunctionSubtrahendMultiplier(std::uint16_t functionIndex) const {
    if (functionIndex < getSubtractExpressionFunctionCount()) {
        return rigDefinition.subtractFunctions[functionIndex].subtrahendMultiplier;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSumExpressionFunctionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.sumFunctions.size());
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getSumExpressionFunctionExpressionIndices(std::uint16_t functionIndex) const {
    if (functionIndex < getSumExpressionFunctionCount()) {
        const auto& expressionIndices = rigDefinition.sumFunctions[functionIndex].expressionIndices;
        return {expressionIndices.data(), expressionIndices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<float> ReaderImpl<TReaderBase>::getSumExpressionFunctionMultipliers(std::uint16_t functionIndex) const {
    if (functionIndex < getSumExpressionFunctionCount()) {
        const auto& multipliers = rigDefinition.sumFunctions[functionIndex].multipliers;
        return {multipliers.data(), multipliers.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getSumExpressionFunctionExpressionIndicesWithCorrectives(std::uint16_t functionIndex) const {
    if (functionIndex < getSumExpressionFunctionCount()) {
        if (cache.sumExpressionFunctionExpressionIndicesWithCorrectives.size() == 0) {
            cache.populateSumExpressionFunctionDataWithCorrectives(this);
        }
        if (functionIndex < cache.sumExpressionFunctionExpressionIndicesWithCorrectives.size()) {
            const auto& expressionIndices = cache.sumExpressionFunctionExpressionIndicesWithCorrectives[functionIndex];
            return {expressionIndices.data(), expressionIndices.size()};
        }
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<float>
ReaderImpl<TReaderBase>::getSumExpressionFunctionMultipliersWithCorrectives(std::uint16_t functionIndex) const {
    if (functionIndex < getSumExpressionFunctionCount()) {
        if (cache.sumExpressionFunctionExpressionMultipliersWithCorrectives.size() == 0) {
            cache.populateSumExpressionFunctionDataWithCorrectives(this);
        }
        if (functionIndex < cache.sumExpressionFunctionExpressionMultipliersWithCorrectives.size()) {
            const auto& multipliers = cache.sumExpressionFunctionExpressionMultipliersWithCorrectives[functionIndex];
            return {multipliers.data(), multipliers.size()};
        }
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPhaseExpressionFunctionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.phaseFunctions.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPhaseExpressionFunctionSourceExpressionIndex(std::uint16_t functionIndex) const {
    if (functionIndex < getPhaseExpressionFunctionCount()) {
        return rigDefinition.phaseFunctions[functionIndex].sourceExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPhaseExpressionFunctionSourceExpressionPhase(std::uint16_t functionIndex) const {
    if (functionIndex < getPhaseExpressionFunctionCount()) {
        return rigDefinition.phaseFunctions[functionIndex].sourceExpressionPhase;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getExpressionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.expressions.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getExpressionName(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        const auto& expressionName = rigDefinition.expressions[expressionIndex].name;
        return {expressionName.data(), expressionName.size()};
    }
    return {};
}

template<class TReaderBase>
inline ExpressionType ReaderImpl<TReaderBase>::getExpressionType(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        return rigDefinition.expressions[expressionIndex].type;
    }
    return ExpressionType::Unspecified;
}

template<class TReaderBase>
inline bool ReaderImpl<TReaderBase>::getExpressionExportedToRig(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        return rigDefinition.expressions[expressionIndex].exportedToRig;
    }
    return false;
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getExpressionPhaseCount(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        return rigDefinition.expressions[expressionIndex].phaseCount;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getExpressionControlIndex(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        return rigDefinition.expressions[expressionIndex].controlIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getExpressionMeshIndices(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        const auto& meshIndices = rigDefinition.expressions[expressionIndex].meshIndices;
        return {meshIndices.data(), meshIndices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<DeformationType>
ReaderImpl<TReaderBase>::getExpressionMeshDeformationTypes(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        const auto& deformationTypes = rigDefinition.expressions[expressionIndex].deformationTypes;
        return {deformationTypes.data(), deformationTypes.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getExpressionAnimatedMapIndices(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        const auto& indices = rigDefinition.expressions[expressionIndex].animatedMapIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getExpressionFunctionIndex(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        return rigDefinition.expressions[expressionIndex].functionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline ExpressionFunctionType ReaderImpl<TReaderBase>::getExpressionFunctionType(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        return rigDefinition.expressions[expressionIndex].functionType;
    }
    return ExpressionFunctionType::Unspecified;
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getExpressionRegionIndices(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        const auto& indices = rigDefinition.expressions[expressionIndex].regionIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getJointIndicesAffectedByExpression(std::uint16_t expressionIndex) const {
    if (expressionIndex < getExpressionCount()) {
        if (cache.jointsAffectedByExpressions.size() == 0) {
            cache.populateJointsAffectedByExpressions(this);
        }
        if (expressionIndex < cache.jointsAffectedByExpressions.size()) {
            const auto& jointIndices = cache.jointsAffectedByExpressions[expressionIndex];
            return {jointIndices.data(), jointIndices.size()};
        }
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDDefinitionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.psdDefinitions.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getPSDDefinitionName(std::uint16_t psdDefinitionIndex) const {
    if (psdDefinitionIndex < getPSDDefinitionCount()) {
        const auto& name = rigDefinition.psdDefinitions[psdDefinitionIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDDefinitionLayer(std::uint16_t psdDefinitionIndex) const {
    if (psdDefinitionIndex < getPSDDefinitionCount()) {
        return rigDefinition.psdDefinitions[psdDefinitionIndex].layer;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDDefinitionComplexExpressionIndex(std::uint16_t psdDefinitionIndex) const {
    if (psdDefinitionIndex < getPSDDefinitionCount()) {
        return rigDefinition.psdDefinitions[psdDefinitionIndex].complexExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDDefinitionTargetExpressionIndex(std::uint16_t psdDefinitionIndex) const {
    if (psdDefinitionIndex < getPSDDefinitionCount()) {
        return rigDefinition.psdDefinitions[psdDefinitionIndex].targetExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDDefinitionCorrectiveExpressionIndex(std::uint16_t psdDefinitionIndex) const {
    if (psdDefinitionIndex < getPSDDefinitionCount()) {
        return rigDefinition.psdDefinitions[psdDefinitionIndex].correctiveExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDNetCount() const {
    return static_cast<std::uint16_t>(rigDefinition.psdNets.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getPSDNetName(std::uint16_t psdNetIndex) const {
    if (psdNetIndex < getPSDNetCount()) {
        const auto& name = rigDefinition.psdNets[psdNetIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getPSDNetInputExpressionIndices(std::uint16_t psdNetIndex) const {
    if (psdNetIndex < getPSDNetCount()) {
        const auto& indices = rigDefinition.psdNets[psdNetIndex].inputExpressionIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDNetOutputExpressionIndex(std::uint16_t psdNetIndex) const {
    if (psdNetIndex < getPSDNetCount()) {
        return rigDefinition.psdNets[psdNetIndex].outputExpressionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline ConstArrayView<float> ReaderImpl<TReaderBase>::getPSDNetValues(std::uint16_t psdNetIndex) const {
    if (psdNetIndex < getPSDNetCount()) {
        const auto& values = rigDefinition.psdNets[psdNetIndex].values;
        return {values.data(), values.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getPSDNetPSDDefinitionIndex(std::uint16_t psdNetIndex) const {
    if (psdNetIndex < getPSDNetCount()) {
        return rigDefinition.psdNets[psdNetIndex].psdDefinitionIndex;
    }
    return static_cast<std::uint16_t>(-1);
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getLODCount() const {
    return static_cast<std::uint16_t>(rigDefinition.lods.size());
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getLODPSDNetIndices(std::uint16_t lod) const {
    if (lod < getLODCount()) {
        const auto& indices = rigDefinition.lods[lod].psdNetIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getLODJointIndices(std::uint16_t lod) const {
    if (lod < getLODCount()) {
        const auto& indices = rigDefinition.lods[lod].jointIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getLODBlendShapeChannelIndices(std::uint16_t lod) const {
    if (lod < getLODCount()) {
        const auto& indices = rigDefinition.lods[lod].blendShapeChannelIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getLODAnimatedMapChannelIndices(std::uint16_t lod) const {
    if (lod < getLODCount()) {
        const auto& indices = rigDefinition.lods[lod].animatedMapChannelIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getLODMeshIndices(std::uint16_t lod) const {
    if (lod < getLODCount()) {
        const auto& indices = rigDefinition.lods[lod].meshIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getMixRegionCount() const {
    return static_cast<std::uint16_t>(rigDefinition.mixRegions.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getMixRegionName(std::uint16_t mixRegionIndex) const {
    if (mixRegionIndex < getMixRegionCount()) {
        const auto& name = rigDefinition.mixRegions[mixRegionIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getMixRegionJointIndices(std::uint16_t mixRegionIndex) const {
    if (mixRegionIndex < getMixRegionCount()) {
        const auto& indices = rigDefinition.mixRegions[mixRegionIndex].jointIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<float> ReaderImpl<TReaderBase>::getMixRegionJointWeights(std::uint16_t mixRegionIndex) const {
    if (mixRegionIndex < getMixRegionCount()) {
        const auto& weights = rigDefinition.mixRegions[mixRegionIndex].jointWeights;
        return {weights.data(), weights.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getMixRegionSplitMapIndices(std::uint16_t mixRegionIndex) const {
    if (mixRegionIndex < getMixRegionCount()) {
        const auto& indices = rigDefinition.mixRegions[mixRegionIndex].splitMapIndices;
        return {indices.data(), indices.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getSymmetryJointMappings() const {
    const auto& mapping = rigDefinition.symmetryJoint.jointMapping;
    return {mapping.data(), mapping.size()};
}

template<class TReaderBase>
inline ConstArrayView<SymmetrySide> ReaderImpl<TReaderBase>::getSymmetryJointSides() const {
    const auto& side = rigDefinition.symmetryJoint.jointSide;
    return {side.data(), side.size()};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSymmetryMeshCount() const {
    return static_cast<std::uint16_t>(rigDefinition.symmetryMeshes.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSymmetryMeshMeshIndex(std::uint16_t symmetryMeshIndex) const {
    if (symmetryMeshIndex < getSymmetryMeshCount()) {
        return rigDefinition.symmetryMeshes[symmetryMeshIndex].meshIndex;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint32_t>
ReaderImpl<TReaderBase>::getSymmetryMeshVertexMappings(std::uint16_t symmetryMeshIndex) const {
    if (symmetryMeshIndex < getSymmetryMeshCount()) {
        const auto& mapping = rigDefinition.symmetryMeshes[symmetryMeshIndex].vertexMapping;
        return {mapping.data(), mapping.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<SymmetrySide> ReaderImpl<TReaderBase>::getSymmetryMeshVertexSides(std::uint16_t symmetryMeshIndex) const {
    if (symmetryMeshIndex < getSymmetryMeshCount()) {
        const auto& side = rigDefinition.symmetryMeshes[symmetryMeshIndex].vertexSide;
        return {side.data(), side.size()};
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getRBFSolverCount() const {
    return static_cast<std::uint16_t>(rigDefinition.rbfSolvers.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getRBFSolverName(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        const auto& name = rigDefinition.rbfSolvers[solverIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline RBFSolverType ReaderImpl<TReaderBase>::getRBFSolverType(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].solverType;
    }
    return RBFSolverType::Unspecified;
}

template<class TReaderBase>
inline RBFDistanceMethod ReaderImpl<TReaderBase>::getRBFSolverDistanceMethod(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].distanceMethod;
    }
    return RBFDistanceMethod::Unspecified;
}

template<class TReaderBase>
inline RBFFunctionType ReaderImpl<TReaderBase>::getRBFSolverFunctionType(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].functionType;
    }
    return RBFFunctionType::Unspecified;
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getRBFSolverInputJointIndices(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].inputJointIndices;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<JointAttributeType>
ReaderImpl<TReaderBase>::getRBFSolverInputJointAttributes(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].inputJointAttributes;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<JointAttributeRepresentation>
ReaderImpl<TReaderBase>::getRBFSolverInputJointAttributeRepresentations(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].inputJointAttributeRepresentations;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getRBFSolverOutputPoseIndices(std::uint16_t solverIndex) const {
    if (solverIndex < getRBFSolverCount()) {
        return rigDefinition.rbfSolvers[solverIndex].outputPoseIndices;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getRBFPoseCount() const {
    return static_cast<std::uint16_t>(rigDefinition.rbfPoses.size());
}

template<class TReaderBase>
inline StringView ReaderImpl<TReaderBase>::getRBFPoseName(std::uint16_t poseIndex) const {
    if (poseIndex < getRBFPoseCount()) {
        const auto& name = rigDefinition.rbfPoses[poseIndex].name;
        return {name.data(), name.size()};
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getRBFPoseInputRawControlIndices(std::uint16_t poseIndex) const {
    if (poseIndex < getRBFPoseCount()) {
        return rigDefinition.rbfPoses[poseIndex].inputRawControlIndices;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getRBFPoseOutputExpressionIndices(std::uint16_t poseIndex) const {
    if (poseIndex < getRBFPoseCount()) {
        return rigDefinition.rbfPoses[poseIndex].outputExpressionIndices;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getTwistCount() const {
    return static_cast<std::uint16_t>(rigDefinition.twists.size());
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getTwistInputJointIndices(std::uint16_t twistIndex) const {
    if (twistIndex < getTwistCount()) {
        return rigDefinition.twists[twistIndex].inputJointIndices;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getTwistOutputJointIndices(std::uint16_t twistIndex) const {
    if (twistIndex < getTwistCount()) {
        return rigDefinition.twists[twistIndex].outputJointIndices;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSwingCount() const {
    return static_cast<std::uint16_t>(rigDefinition.swings.size());
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getSwingInputJointIndices(std::uint16_t swingIndex) const {
    if (swingIndex < getSwingCount()) {
        return rigDefinition.swings[swingIndex].inputJointIndices;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t> ReaderImpl<TReaderBase>::getSwingOutputJointIndices(std::uint16_t swingIndex) const {
    if (swingIndex < getSwingCount()) {
        return rigDefinition.swings[swingIndex].outputJointIndices;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSkinTransferCount() const {
    return static_cast<std::uint16_t>(rigDefinition.skinTransfers.size());
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSkinTransferGeometryMeshIndex(std::uint16_t skinTransferIndex) const {
    if (skinTransferIndex < getSkinTransferCount()) {
        return rigDefinition.skinTransfers[skinTransferIndex].geometryMeshIndex;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSkinTransferTargetMeshIndex(std::uint16_t skinTransferIndex) const {
    if (skinTransferIndex < getSkinTransferCount()) {
        return rigDefinition.skinTransfers[skinTransferIndex].targetMeshIndex;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSkinTransferSourceMeshIndex(std::uint16_t skinTransferIndex) const {
    if (skinTransferIndex < getSkinTransferCount()) {
        return rigDefinition.skinTransfers[skinTransferIndex].sourceMeshIndex;
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSkinTransferMappingCount(std::uint16_t skinTransferIndex) const {
    if (skinTransferIndex < getSkinTransferCount()) {
        return static_cast<std::uint16_t>(rigDefinition.skinTransfers[skinTransferIndex].mappings.size());
    }
    return {};
}

template<class TReaderBase>
inline std::uint16_t ReaderImpl<TReaderBase>::getSkinTransferTargetJointIndex(std::uint16_t skinTransferIndex,
                                                                              std::uint16_t mappingIndex) const {
    if ((skinTransferIndex < getSkinTransferCount()) && (mappingIndex < getSkinTransferMappingCount(skinTransferIndex))) {
        return rigDefinition.skinTransfers[skinTransferIndex].mappings[mappingIndex].targetJointIndex;
    }
    return {};
}

template<class TReaderBase>
inline ConstArrayView<std::uint16_t>
ReaderImpl<TReaderBase>::getSkinTransferSourceJointIndices(std::uint16_t skinTransferIndex, std::uint16_t mappingIndex) const {
    if ((skinTransferIndex < getSkinTransferCount()) && (mappingIndex < getSkinTransferMappingCount(skinTransferIndex))) {
        return rigDefinition.skinTransfers[skinTransferIndex].mappings[mappingIndex].sourceJointIndices;
    }
    return {};
}

#ifdef _MSC_VER
    #pragma warning(pop)
#endif

}  // namespace rdf
