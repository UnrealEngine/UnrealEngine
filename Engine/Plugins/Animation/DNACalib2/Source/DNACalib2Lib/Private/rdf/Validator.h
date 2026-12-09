// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/TypeDefs.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <functional>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

class RigDefinitionReader;

extern const sc::StatusCode AnimatedMapTextureMapIndexOORError;
extern const sc::StatusCode AnimatedMapTextureMaskIndexOORError;
extern const sc::StatusCode GUIToRawMappingGUIControlIndexOORError;
extern const sc::StatusCode GUIToRawMappingRawControlIndexOORError;
extern const sc::StatusCode ExpressionExportedWithoutControlError;
extern const sc::StatusCode ExpressionControlIndexOORError;
extern const sc::StatusCode ExpressionSplitFuncIndexOORError;
extern const sc::StatusCode ExpressionSubtractFuncIndexOORError;
extern const sc::StatusCode ExpressionSumFuncIndexOORError;
extern const sc::StatusCode ExpressionPhaseFuncIndexOORError;
extern const sc::StatusCode ExpressionMeshDeformationSizeMismatchError;
extern const sc::StatusCode ExpressionMeshIndexOORError;
extern const sc::StatusCode ExpressionAnimatedMapIndexOORError;
extern const sc::StatusCode ExpressionRegionIndexOORError;
extern const sc::StatusCode ExpressionJointIndexOORError;
extern const sc::StatusCode SplitFuncSourceExprOORError;
extern const sc::StatusCode SplitFuncSplitJointOORError;
extern const sc::StatusCode SplitFuncSplitMapOORError;
extern const sc::StatusCode SubtractFuncMinuendOORError;
extern const sc::StatusCode SubtractFuncSubtrahendOORError;
extern const sc::StatusCode SumFuncExprOORError;
extern const sc::StatusCode PhaseFuncSourceExprOORError;
extern const sc::StatusCode PhaseFuncNameMismatchError;
extern const sc::StatusCode JointGroupDuplicateJointError;
extern const sc::StatusCode JointGroupJointOORError;
extern const sc::StatusCode JointHierarchyParentOORError;
extern const sc::StatusCode JointHierarchyRootCountError;
extern const sc::StatusCode LODAnimatedMapIndexOORError;
extern const sc::StatusCode LODJointIndexOORError;
extern const sc::StatusCode LODMeshIndexOORError;
extern const sc::StatusCode LODPSDNetIndexOORError;
extern const sc::StatusCode MeshShaderIndexOORError;
extern const sc::StatusCode MixRegionJointIndexOORError;
extern const sc::StatusCode MixRegionSplitMapIndexOORError;
extern const sc::StatusCode PSDDefComplexExprOORError;
extern const sc::StatusCode PSDDefTargetExprOORError;
extern const sc::StatusCode PSDDefCorrectiveExprOORError;
extern const sc::StatusCode PSDDefComplexTypeNotSumError;
extern const sc::StatusCode PSDDefTargetTypeNotNoOpError;
extern const sc::StatusCode PSDDefCorrectiveTypeNotSubtractError;
extern const sc::StatusCode PSDNetNameMismatchError;
extern const sc::StatusCode PSDNetComplexNotSumTypeError;
extern const sc::StatusCode PSDNetOutputNotCorrectiveError;
extern const sc::StatusCode PSDNetSplitInputNotSplitError;
extern const sc::StatusCode PSDNetInputExprNotInComplexSumError;
extern const sc::StatusCode RBFSolverInputJointOORError;
extern const sc::StatusCode RBFSolverOutputPoseOORError;
extern const sc::StatusCode RBFSolverAttrSizeMismatchError;
extern const sc::StatusCode RBFSolverAttrReprSizeMismatchError;
extern const sc::StatusCode RBFSolverAttrReprNotVectorError;
extern const sc::StatusCode RBFSolverRotationReprInvalidError;
extern const sc::StatusCode RBFSolverAttrTypeInvalidError;
extern const sc::StatusCode RBFPoseInputRawControlOORError;
extern const sc::StatusCode RBFPoseOutputExpressionOORError;
extern const sc::StatusCode RegionJointIndexOORError;
extern const sc::StatusCode RegionDuplicateNameError;
extern const sc::StatusCode ShaderParameterIndexOORError;
extern const sc::StatusCode ShaderInputIndexOORError;
extern const sc::StatusCode ShaderTextureMapIndexOORError;
extern const sc::StatusCode SkinTransferGeometryMeshOORError;
extern const sc::StatusCode SkinTransferTargetMeshOORError;
extern const sc::StatusCode SkinTransferSourceMeshOORError;
extern const sc::StatusCode SkinTransferMappingTargetJointOORError;
extern const sc::StatusCode SkinTransferMappingSourceJointOORError;
extern const sc::StatusCode SplitJointGroupIndexOORError;
extern const sc::StatusCode SplitJointMultiplierRangeError;
extern const sc::StatusCode SplitMapMeshIndexOORError;
extern const sc::StatusCode SplitMapWeightRangeError;
extern const sc::StatusCode SymmetryJointMappingSideSizeMismatchError;
extern const sc::StatusCode SymmetryJointMappingCountMismatchError;
extern const sc::StatusCode SymmetryJointSideCenterOrNoSymmetryError;
extern const sc::StatusCode SymmetryJointReciprocityError;
extern const sc::StatusCode SymmetryJointSideLeftOrRightError;
extern const sc::StatusCode SymmetryMeshIndexOORError;
extern const sc::StatusCode SymmetryMeshVertexMappingSideSizeMismatchError;
extern const sc::StatusCode SymmetryMeshVertexMappingCountMismatchError;
extern const sc::StatusCode SymmetryMeshVertexSideCenterOrNoSymmetryError;
extern const sc::StatusCode SymmetryMeshVertexReciprocityError;
extern const sc::StatusCode SymmetryMeshVertexSideLeftOrRightError;
extern const sc::StatusCode TextureMapTypeIndexOORError;
extern const sc::StatusCode TwistInputJointOORError;
extern const sc::StatusCode TwistOutputJointOORError;
extern const sc::StatusCode SwingInputJointOORError;
extern const sc::StatusCode SwingOutputJointOORError;

void validate(const RigDefinitionReader* reader);

}  // namespace rdf
