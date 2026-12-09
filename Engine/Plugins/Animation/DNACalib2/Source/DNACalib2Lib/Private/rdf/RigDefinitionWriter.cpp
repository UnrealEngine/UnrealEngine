// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <rdf/RigDefinitionWriter.h>

#include <rdf/RigDefinitionReader.h>

namespace rdf {

void RigDefinitionWriter::setFrom(const RigDefinitionReader* source) {
    // AnimatedMapReader
    clearAnimatedMaps();
    for (std::uint16_t ami = static_cast<std::uint16_t>(source->getAnimatedMapCount() - 1);  // -V621
         ami != static_cast<std::uint16_t>(-1);
         --ami) {
        setAnimatedMapTextureMapIndex(ami, source->getAnimatedMapTextureMapIndex(ami));
        const auto indices = source->getAnimatedMapTextureMaskIndices(ami);
        setAnimatedMapTextureMaskIndices(ami, indices.data(), static_cast<std::uint16_t>(indices.size()));
    }

    // ControlReader
    clearGUIControls();
    for (std::uint16_t gci = static_cast<std::uint16_t>(source->getGUIControlCount() - 1);  // -V621
         gci != static_cast<std::uint16_t>(-1);
         --gci) {
        setGUIControlName(gci, *source->getGUIControlName(gci));
        setGUIControlFromValue(gci, source->getGUIControlFromValue(gci));
        setGUIControlToValue(gci, source->getGUIControlToValue(gci));
    }

    clearControls();
    for (std::uint16_t rci = static_cast<std::uint16_t>(source->getControlCount() - 1);  // -V621
         rci != static_cast<std::uint16_t>(-1);
         --rci) {
        setControlName(rci, *source->getControlName(rci));
        setControlType(rci, source->getControlType(rci));
        setControlFromValue(rci, source->getControlFromValue(rci));
        setControlToValue(rci, source->getControlToValue(rci));
        setControlExportedToRig(rci, source->getControlExportedToRig(rci));
    }

    clearGUIToRaw();
    for (std::uint16_t mi = static_cast<std::uint16_t>(source->getGUIToRawCount() - 1);  // -V621
         mi != static_cast<std::uint16_t>(-1);
         --mi) {
        setGUIToRawInputIndex(mi, source->getGUIToRawInputIndex(mi));
        setGUIToRawOutputIndex(mi, source->getGUIToRawOutputIndex(mi));
        setGUIToRawFromValue(mi, source->getGUIToRawFromValue(mi));
        setGUIToRawToValue(mi, source->getGUIToRawToValue(mi));
        setGUIToRawSlopeValue(mi, source->getGUIToRawSlopeValue(mi));
        setGUIToRawCutValue(mi, source->getGUIToRawCutValue(mi));
    }

    // DescriptorReader
    setTranslationUnit(source->getTranslationUnit());
    setRotationUnit(source->getRotationUnit());
    setCoordinateSystem(source->getCoordinateSystem());
    setDBComplexity(source->getDBComplexity());
    setDBName(source->getDBName());

    // ExpressionReader
    clearExpressions();
    for (std::uint16_t ei = static_cast<std::uint16_t>(source->getExpressionCount() - 1);  // -V621
         ei != static_cast<std::uint16_t>(-1);
         --ei) {
        setExpressionName(ei, *source->getExpressionName(ei));
        setExpressionType(ei, source->getExpressionType(ei));
        setExpressionExportedToRig(ei, source->getExpressionExportedToRig(ei));
        setExpressionPhaseCount(ei, source->getExpressionPhaseCount(ei));
        setExpressionControlIndex(ei, source->getExpressionControlIndex(ei));
        const auto meshIndices = source->getExpressionMeshIndices(ei);
        setExpressionMeshIndices(ei, meshIndices.data(), static_cast<std::uint16_t>(meshIndices.size()));
        const auto meshDeformationTypes = source->getExpressionMeshDeformationTypes(ei);
        setExpressionMeshDeformationTypes(ei,
                                          meshDeformationTypes.data(),
                                          static_cast<std::uint16_t>(meshDeformationTypes.size()));
        const auto animMapIndices = source->getExpressionAnimatedMapIndices(ei);
        setExpressionAnimatedMapIndices(ei, animMapIndices.data(), static_cast<std::uint16_t>(animMapIndices.size()));
        setExpressionFunctionIndex(ei, source->getExpressionFunctionIndex(ei));
        setExpressionFunctionType(ei, source->getExpressionFunctionType(ei));
        const auto regionIndices = source->getExpressionRegionIndices(ei);
        setExpressionRegionIndices(ei, regionIndices.data(), static_cast<std::uint16_t>(regionIndices.size()));
    }

    // FunctionReader
    clearSplitExpressionFunctions();
    for (std::uint16_t fi = static_cast<std::uint16_t>(source->getSplitExpressionFunctionCount() - 1);  // -V621
         fi != static_cast<std::uint16_t>(-1);
         --fi) {
        setSplitExpressionFunctionSourceExpressionIndex(fi, source->getSplitExpressionFunctionSourceExpressionIndex(fi));
        const auto splitMapIndices = source->getSplitExpressionFunctionSplitMapIndices(fi);
        setSplitExpressionFunctionSplitMapIndices(fi, splitMapIndices.data(), static_cast<std::uint16_t>(splitMapIndices.size()));
        const auto splitJointIndices = source->getSplitExpressionFunctionSplitJointsIndices(fi);
        setSplitExpressionFunctionSplitJointsIndices(fi,
                                                     splitJointIndices.data(),
                                                     static_cast<std::uint16_t>(splitJointIndices.size()));
    }

    clearSubtractExpressionFunctions();
    for (std::uint16_t fi = static_cast<std::uint16_t>(source->getSubtractExpressionFunctionCount() - 1);  // -V621
         fi != static_cast<std::uint16_t>(-1);
         --fi) {
        setSubtractExpressionFunctionMinuendExpressionIndex(fi, source->getSubtractExpressionFunctionMinuendExpressionIndex(fi));
        setSubtractExpressionFunctionSubtrahendExpressionIndex(
            fi,
            source->getSubtractExpressionFunctionSubtrahendExpressionIndex(fi));
        setSubtractExpressionFunctionMinuendMultiplier(fi, source->getSubtractExpressionFunctionMinuendMultiplier(fi));
        setSubtractExpressionFunctionSubtrahendMultiplier(fi, source->getSubtractExpressionFunctionSubtrahendMultiplier(fi));
    }

    clearSumExpressionFunctions();
    for (std::uint16_t fi = static_cast<std::uint16_t>(source->getSumExpressionFunctionCount() - 1);  // -V621
         fi != static_cast<std::uint16_t>(-1);
         --fi) {
        const auto exprIndices = source->getSumExpressionFunctionExpressionIndices(fi);
        setSumExpressionFunctionExpressionIndices(fi, exprIndices.data(), static_cast<std::uint16_t>(exprIndices.size()));
        const auto multipliers = source->getSumExpressionFunctionMultipliers(fi);
        setSumExpressionFunctionMultipliers(fi, multipliers.data(), static_cast<std::uint16_t>(multipliers.size()));
    }

    clearPhaseExpressionFunctions();
    for (std::uint16_t fi = static_cast<std::uint16_t>(source->getPhaseExpressionFunctionCount() - 1);  // -V621
         fi != static_cast<std::uint16_t>(-1);
         --fi) {
        setPhaseExpressionFunctionSourceExpressionIndex(fi, source->getPhaseExpressionFunctionSourceExpressionIndex(fi));
        setPhaseExpressionFunctionSourceExpressionPhase(fi, source->getPhaseExpressionFunctionSourceExpressionPhase(fi));
    }

    // JointGroupReader
    clearJointGroups();
    for (std::uint16_t jgi = static_cast<std::uint16_t>(source->getJointGroupCount() - 1);  // -V621
         jgi != static_cast<std::uint16_t>(-1);
         --jgi) {
        setJointGroupName(jgi, *source->getJointGroupName(jgi));
        const auto jointIndices = source->getJointGroupJointIndices(jgi);
        setJointGroupJointIndices(jgi, jointIndices.data(), static_cast<std::uint16_t>(jointIndices.size()));
    }

    // RegionReader
    clearRegions();
    for (std::uint16_t ri = static_cast<std::uint16_t>(source->getRegionCount() - 1);  // -V621
         ri != static_cast<std::uint16_t>(-1);
         --ri) {
        setRegionName(ri, *source->getRegionName(ri));
        const auto jointIndices = source->getRegionJointIndices(ri);
        setRegionJointIndices(ri, jointIndices.data(), static_cast<std::uint16_t>(jointIndices.size()));
    }

    // JointReader
    clearJoints();
    const auto hierarchy = source->getJointHierarchy();
    setJointHierarchy(hierarchy.data(), static_cast<std::uint16_t>(hierarchy.size()));
    for (std::uint16_t ji = static_cast<std::uint16_t>(source->getJointCount() - 1);  // -V621
         ji != static_cast<std::uint16_t>(-1);
         --ji) {
        setJointName(ji, *source->getJointName(ji));
        setJointColor(ji, source->getJointColor(ji));
        setJointRadius(ji, source->getJointRadius(ji));
    }

    // LODReader
    clearLODs();
    for (std::uint16_t li = static_cast<std::uint16_t>(source->getLODCount() - 1);  // -V621
         li != static_cast<std::uint16_t>(-1);
         --li) {
        const auto psdNetIndices = source->getLODPSDNetIndices(li);
        setLODPSDNetIndices(li, psdNetIndices.data(), static_cast<std::uint16_t>(psdNetIndices.size()));
        const auto jointIndices = source->getLODJointIndices(li);
        setLODJointIndices(li, jointIndices.data(), static_cast<std::uint16_t>(jointIndices.size()));
        const auto blendShapeIndices = source->getLODBlendShapeChannelIndices(li);
        setLODBlendShapeChannelIndices(li, blendShapeIndices.data(), static_cast<std::uint16_t>(blendShapeIndices.size()));
        const auto animMapIndices = source->getLODAnimatedMapChannelIndices(li);
        setLODAnimatedMapChannelIndices(li, animMapIndices.data(), static_cast<std::uint16_t>(animMapIndices.size()));
        const auto meshIndices = source->getLODMeshIndices(li);
        setLODMeshIndices(li, meshIndices.data(), static_cast<std::uint16_t>(meshIndices.size()));
    }

    // MeshReader
    clearMeshes();
    for (std::uint16_t mi = static_cast<std::uint16_t>(source->getMeshCount() - 1);  // -V621
         mi != static_cast<std::uint16_t>(-1);
         --mi) {
        setMeshName(mi, *source->getMeshName(mi));
        setMeshShaderIndex(mi, source->getMeshShaderIndex(mi));
        setMeshExportedToRig(mi, source->getMeshExportedToRig(mi));
        setMeshVertexCount(mi, source->getMeshVertexCount(mi));
        setMeshUVCount(mi, source->getMeshUVCount(mi));
        setMeshFaceCount(mi, source->getMeshFaceCount(mi));
        for (std::uint32_t fi = source->getMeshFaceCount(mi) - 1u; fi != static_cast<std::uint32_t>(-1); --fi) {
            const auto vertexIndices = source->getMeshFaceVertexIndices(mi, fi);
            setMeshFaceVertexIndices(mi, fi, vertexIndices.data(), static_cast<std::uint32_t>(vertexIndices.size()));
        }
        setMeshMaximumInfluencePerVertex(mi, source->getMeshMaximumInfluencePerVertex(mi));
        setMeshBlendShapeChannelCount(mi, source->getMeshBlendShapeChannelCount(mi));
    }

    // MixRegionReader
    clearMixRegions();
    for (std::uint16_t mri = static_cast<std::uint16_t>(source->getMixRegionCount() - 1);  // -V621
         mri != static_cast<std::uint16_t>(-1);
         --mri) {
        setMixRegionName(mri, *source->getMixRegionName(mri));
        const auto jointIndices = source->getMixRegionJointIndices(mri);
        setMixRegionJointIndices(mri, jointIndices.data(), static_cast<std::uint16_t>(jointIndices.size()));
        const auto jointWeights = source->getMixRegionJointWeights(mri);
        setMixRegionJointWeights(mri, jointWeights.data(), static_cast<std::uint16_t>(jointWeights.size()));
        const auto splitMapIndices = source->getMixRegionSplitMapIndices(mri);
        setMixRegionSplitMapIndices(mri, splitMapIndices.data(), static_cast<std::uint16_t>(splitMapIndices.size()));
    }

    // PSDDefinitionReader
    clearPSDDefinitions();
    for (std::uint16_t pi = static_cast<std::uint16_t>(source->getPSDDefinitionCount() - 1);  // -V621
         pi != static_cast<std::uint16_t>(-1);
         --pi) {
        setPSDDefinitionName(pi, *source->getPSDDefinitionName(pi));
        setPSDDefinitionLayer(pi, source->getPSDDefinitionLayer(pi));
        setPSDDefinitionComplexExpressionIndex(pi, source->getPSDDefinitionComplexExpressionIndex(pi));
        setPSDDefinitionTargetExpressionIndex(pi, source->getPSDDefinitionTargetExpressionIndex(pi));
        setPSDDefinitionCorrectiveExpressionIndex(pi, source->getPSDDefinitionCorrectiveExpressionIndex(pi));
    }

    // PSDNetReader
    clearPSDNets();
    for (std::uint16_t pi = static_cast<std::uint16_t>(source->getPSDNetCount() - 1);  // -V621
         pi != static_cast<std::uint16_t>(-1);
         --pi) {
        setPSDNetName(pi, *source->getPSDNetName(pi));
        const auto exprIndices = source->getPSDNetInputExpressionIndices(pi);
        setPSDNetInputExpressionIndices(pi, exprIndices.data(), static_cast<std::uint16_t>(exprIndices.size()));
        const auto values = source->getPSDNetValues(pi);
        setPSDNetValues(pi, values.data(), static_cast<std::uint16_t>(values.size()));
        setPSDNetOutputExpressionIndex(pi, source->getPSDNetOutputExpressionIndex(pi));
        setPSDNetPSDDefinitionIndex(pi, source->getPSDNetPSDDefinitionIndex(pi));
    }

    // RBFReader
    clearRBFSolvers();
    for (std::uint16_t si = static_cast<std::uint16_t>(source->getRBFSolverCount() - 1);  // -V621
         si != static_cast<std::uint16_t>(-1);
         --si) {
        setRBFSolverName(si, *source->getRBFSolverName(si));
        setRBFSolverType(si, source->getRBFSolverType(si));
        setRBFSolverDistanceMethod(si, source->getRBFSolverDistanceMethod(si));
        setRBFSolverFunctionType(si, source->getRBFSolverFunctionType(si));
        const auto jointIndices = source->getRBFSolverInputJointIndices(si);
        setRBFSolverInputJointIndices(si, jointIndices.data(), static_cast<std::uint16_t>(jointIndices.size()));
        const auto jointAttrs = source->getRBFSolverInputJointAttributes(si);
        setRBFSolverInputJointAttributes(si, jointAttrs.data(), static_cast<std::uint16_t>(jointAttrs.size()));
        const auto jointAttrReprs = source->getRBFSolverInputJointAttributeRepresentations(si);
        setRBFSolverInputJointAttributeRepresentations(si,
                                                       jointAttrReprs.data(),
                                                       static_cast<std::uint16_t>(jointAttrReprs.size()));
        const auto poseIndices = source->getRBFSolverOutputPoseIndices(si);
        setRBFSolverOutputPoseIndices(si, poseIndices.data(), static_cast<std::uint16_t>(poseIndices.size()));
    }

    clearRBFPoses();
    for (std::uint16_t pi = static_cast<std::uint16_t>(source->getRBFPoseCount() - 1);  // -V621
         pi != static_cast<std::uint16_t>(-1);
         --pi) {
        setRBFPoseName(pi, *source->getRBFPoseName(pi));
        const auto rawCtrlIndices = source->getRBFPoseInputRawControlIndices(pi);
        setRBFPoseInputRawControlIndices(pi, rawCtrlIndices.data(), static_cast<std::uint16_t>(rawCtrlIndices.size()));
        const auto exprIndices = source->getRBFPoseOutputExpressionIndices(pi);
        setRBFPoseOutputExpressionIndices(pi, exprIndices.data(), static_cast<std::uint16_t>(exprIndices.size()));
    }

    // ShaderReader
    clearShaders();
    for (std::uint16_t si = static_cast<std::uint16_t>(source->getShaderCount() - 1);  // -V621
         si != static_cast<std::uint16_t>(-1);
         --si) {
        setShaderName(si, *source->getShaderName(si));
        setShaderType(si, source->getShaderType(si));
        const auto paramIndices = source->getShaderParameterIndices(si);
        setShaderParameterIndices(si, paramIndices.data(), static_cast<std::uint16_t>(paramIndices.size()));
        const auto inputIndices = source->getShaderInputIndices(si);
        setShaderInputIndices(si, inputIndices.data(), static_cast<std::uint16_t>(inputIndices.size()));
    }

    clearShaderParameters();
    for (std::uint16_t spi = static_cast<std::uint16_t>(source->getShaderParameterCount() - 1);  // -V621
         spi != static_cast<std::uint16_t>(-1);
         --spi) {
        setShaderParameterName(spi, *source->getShaderParameterName(spi));
        setShaderParameterValue(spi, source->getShaderParameterValue(spi));
    }

    clearShaderInputs();
    for (std::uint16_t sii = static_cast<std::uint16_t>(source->getShaderInputCount() - 1);  // -V621
         sii != static_cast<std::uint16_t>(-1);
         --sii) {
        setShaderInputName(sii, *source->getShaderInputName(sii));
        setShaderInputTextureMapTypeIndex(sii, source->getShaderInputTextureMapTypeIndex(sii));
    }

    // SkinTransferReader
    clearSkinTransfers();
    for (std::uint16_t sti = static_cast<std::uint16_t>(source->getSkinTransferCount() - 1);  // -V621
         sti != static_cast<std::uint16_t>(-1);
         --sti) {
        setSkinTransferGeometryMeshIndex(sti, source->getSkinTransferGeometryMeshIndex(sti));
        setSkinTransferTargetMeshIndex(sti, source->getSkinTransferTargetMeshIndex(sti));
        setSkinTransferSourceMeshIndex(sti, source->getSkinTransferSourceMeshIndex(sti));
        for (std::uint16_t stmi = static_cast<std::uint16_t>(source->getSkinTransferMappingCount(sti) - 1);  // -V621
             stmi != static_cast<std::uint16_t>(-1);
             --stmi) {
            setSkinTransferTargetJointIndex(sti, stmi, source->getSkinTransferTargetJointIndex(sti, stmi));
            const auto jointIndices = source->getSkinTransferSourceJointIndices(sti, stmi);
            setSkinTransferSourceJointIndices(sti, stmi, jointIndices.data(), static_cast<std::uint16_t>(jointIndices.size()));
        }
    }

    // SplitJointsReader
    clearSplitJoints();
    for (std::uint16_t sji = static_cast<std::uint16_t>(source->getSplitJointsCount() - 1);  // -V621
         sji != static_cast<std::uint16_t>(-1);
         --sji) {
        setSplitJointsJointGroupIndex(sji, source->getSplitJointsJointGroupIndex(sji));
        setSplitJointsMultiplier(sji, source->getSplitJointsMultiplier(sji));
        setSplitJointsRotation(sji, source->getSplitJointsRotation(sji));
    }

    // SplitMapReader
    clearSplitMaps();
    for (std::uint16_t smi = static_cast<std::uint16_t>(source->getSplitMapCount() - 1);  // -V621
         smi != static_cast<std::uint16_t>(-1);
         --smi) {
        setSplitMapName(smi, *source->getSplitMapName(smi));
        setSplitMapMeshIndex(smi, source->getSplitMapMeshIndex(smi));
        const auto weights = source->getSplitMapWeights(smi);
        setSplitMapWeights(smi, weights.data(), static_cast<std::uint32_t>(weights.size()));
    }

    // SymmetryReader
    const auto symmetryJointMappings = source->getSymmetryJointMappings();
    setSymmetryJointMappings(symmetryJointMappings.data(), static_cast<std::uint16_t>(symmetryJointMappings.size()));
    const auto symmetryJointSides = source->getSymmetryJointSides();
    setSymmetryJointSides(symmetryJointSides.data(), static_cast<std::uint16_t>(symmetryJointSides.size()));
    clearSymmetryMeshes();
    for (std::uint16_t smi = static_cast<std::uint16_t>(source->getSymmetryMeshCount() - 1);  // -V621
         smi != static_cast<std::uint16_t>(-1);
         --smi) {
        setSymmetryMeshMeshIndex(smi, source->getSymmetryMeshMeshIndex(smi));
        const auto vertexMapping = source->getSymmetryMeshVertexMappings(smi);
        setSymmetryMeshVertexMappings(smi, vertexMapping.data(), static_cast<std::uint32_t>(vertexMapping.size()));
        const auto vertexSides = source->getSymmetryMeshVertexSides(smi);
        setSymmetryMeshVertexSides(smi, vertexSides.data(), static_cast<std::uint32_t>(vertexSides.size()));
    }

    // TextureMapReader
    clearTextureMaps();
    for (std::uint16_t tmi = static_cast<std::uint16_t>(source->getTextureMapCount() - 1);  // -V621
         tmi != static_cast<std::uint16_t>(-1);
         --tmi) {
        setTextureMapName(tmi, *source->getTextureMapName(tmi));
        setTextureMapTypeIndex(tmi, source->getTextureMapTypeIndex(tmi));
        setTextureMapBase(tmi, source->getTextureMapBase(tmi));
    }

    // TextureMapTypeReader
    clearTextureMapTypes();
    for (std::uint16_t tmti = static_cast<std::uint16_t>(source->getTextureMapTypeCount() - 1);  // -V621
         tmti != static_cast<std::uint16_t>(-1);
         --tmti) {
        setTextureMapTypeName(tmti, *source->getTextureMapTypeName(tmti));
    }

    // TextureMaskReader
    clearTextureMasks();
    for (std::uint16_t tmi = static_cast<std::uint16_t>(source->getTextureMaskCount() - 1);  // -V621
         tmi != static_cast<std::uint16_t>(-1);
         --tmi) {
        setTextureMaskName(tmi, *source->getTextureMaskName(tmi));
    }

    // TwistSwingReader
    clearTwists();
    for (std::uint16_t ti = static_cast<std::uint16_t>(source->getTwistCount() - 1);  // -V621
         ti != static_cast<std::uint16_t>(-1);
         --ti) {
        const auto inputIndices = source->getTwistInputJointIndices(ti);
        setTwistInputJointIndices(ti, inputIndices.data(), static_cast<std::uint16_t>(inputIndices.size()));
        const auto outputIndices = source->getTwistOutputJointIndices(ti);
        setTwistOutputJointIndices(ti, outputIndices.data(), static_cast<std::uint16_t>(outputIndices.size()));
    }

    clearSwings();
    for (std::uint16_t si = static_cast<std::uint16_t>(source->getSwingCount() - 1);  // -V621
         si != static_cast<std::uint16_t>(-1);
         --si) {
        const auto inputIndices = source->getSwingInputJointIndices(si);
        setSwingInputJointIndices(si, inputIndices.data(), static_cast<std::uint16_t>(inputIndices.size()));
        const auto outputIndices = source->getSwingOutputJointIndices(si);
        setSwingOutputJointIndices(si, outputIndices.data(), static_cast<std::uint16_t>(outputIndices.size()));
    }
}

}  // namespace rdf
