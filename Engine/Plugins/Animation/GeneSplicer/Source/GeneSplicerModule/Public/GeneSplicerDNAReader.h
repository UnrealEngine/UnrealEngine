// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DNAReader.h"

#include "CoreMinimal.h"
#include "Math/Vector.h"
#include "UObject/NoExportTypes.h"
#include "UObject/ObjectMacros.h"

/**
	@brief A UE wrapper for a special purpose DNA Reader type which serves as the output parameter of GeneSplicer.
*/
class FGeneSplicerDNAReader : public IDNAReader
{
public:
	GENESPLICERMODULE_API explicit FGeneSplicerDNAReader(IDNAReader* Source);

	// Header
	GENESPLICERMODULE_API uint16 GetFileFormatGeneration() const override;
	GENESPLICERMODULE_API uint16 GetFileFormatVersion() const override;
	// Descriptor
	GENESPLICERMODULE_API FString GetName() const override;
	GENESPLICERMODULE_API EArchetype GetArchetype() const override;
	GENESPLICERMODULE_API EGender GetGender() const override;
	GENESPLICERMODULE_API uint16 GetAge() const override;
	GENESPLICERMODULE_API uint32 GetMetaDataCount() const override;
	GENESPLICERMODULE_API FString GetMetaDataKey(uint32 Index) const override;
	GENESPLICERMODULE_API FString GetMetaDataValue(const FString& Key) const override;
	GENESPLICERMODULE_API ETranslationUnit GetTranslationUnit() const override;
	GENESPLICERMODULE_API ERotationUnit GetRotationUnit() const override;
	GENESPLICERMODULE_API FCoordinateSystem GetCoordinateSystem() const override;
	GENESPLICERMODULE_API ERotationSequence GetRotationSequence() const override;
	GENESPLICERMODULE_API FRotationSign GetRotationSign() const override;
	GENESPLICERMODULE_API EFaceWindingOrder GetFaceWindingOrder() const override;
	GENESPLICERMODULE_API uint16 GetLODCount() const override;
	GENESPLICERMODULE_API uint16 GetDBMaxLOD() const override;
	GENESPLICERMODULE_API FString GetDBComplexity() const override;
	GENESPLICERMODULE_API FString GetDBName() const override;
	// Definition
	GENESPLICERMODULE_API uint16 GetGUIControlCount() const override;
	GENESPLICERMODULE_API FString GetGUIControlName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetRawControlCount() const override;
	GENESPLICERMODULE_API FString GetRawControlName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetJointCount() const override;
	GENESPLICERMODULE_API FString GetJointName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetJointIndexListCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetJointIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API uint16 GetJointParentIndex(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetBlendShapeChannelCount() const override;
	GENESPLICERMODULE_API FString GetBlendShapeChannelName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetBlendShapeChannelIndexListCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetBlendShapeChannelIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API uint16 GetAnimatedMapCount() const override;
	GENESPLICERMODULE_API FString GetAnimatedMapName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetAnimatedMapIndexListCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetAnimatedMapIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API uint16 GetMeshCount() const override;
	GENESPLICERMODULE_API FString GetMeshName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetMeshIndexListCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMeshIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API uint16 GetMeshBlendShapeChannelMappingCount() const override;
	GENESPLICERMODULE_API FMeshBlendShapeChannelMapping GetMeshBlendShapeChannelMapping(uint16 Index) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMeshBlendShapeChannelMappingIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API FVector GetNeutralJointTranslation(uint16 Index) const override;
	GENESPLICERMODULE_API FVector GetNeutralJointRotation(uint16 Index) const override;
	// Behavior
	GENESPLICERMODULE_API TArrayView<const uint16> GetGUIToRawInputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetGUIToRawOutputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetGUIToRawFromValues() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetGUIToRawToValues() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetGUIToRawSlopeValues() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetGUIToRawCutValues() const override;
	GENESPLICERMODULE_API uint16 GetPSDCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetPSDRowIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetPSDColumnIndices() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetPSDValues() const override;
	GENESPLICERMODULE_API uint16 GetJointRowCount() const override;
	GENESPLICERMODULE_API uint16 GetJointColumnCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetJointVariableAttributeIndices(uint16 LOD) const override;
	GENESPLICERMODULE_API uint16 GetJointGroupCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetJointGroupLODs(uint16 JointGroupIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetJointGroupInputIndices(uint16 JointGroupIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetJointGroupOutputIndices(uint16 JointGroupIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetJointGroupValues(uint16 JointGroupIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetJointGroupJointIndices(uint16 JointGroupIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetBlendShapeChannelLODs() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetBlendShapeChannelOutputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetBlendShapeChannelInputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetAnimatedMapLODs() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetAnimatedMapInputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetAnimatedMapOutputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetAnimatedMapFromValues() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetAnimatedMapToValues() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetAnimatedMapSlopeValues() const override;
	GENESPLICERMODULE_API TArrayView<const float> GetAnimatedMapCutValues() const override;
	// Geometry
	GENESPLICERMODULE_API uint32 GetVertexPositionCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API FVector GetVertexPosition(uint16 MeshIndex, uint32 VertexIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetVertexPositionXs(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetVertexPositionYs(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetVertexPositionZs(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API uint32 GetVertexTextureCoordinateCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API FTextureCoordinate GetVertexTextureCoordinate(uint16 MeshIndex, uint32 TextureCoordinateIndex) const override;
	GENESPLICERMODULE_API uint32 GetVertexNormalCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API FVector GetVertexNormal(uint16 MeshIndex, uint32 NormalIndex) const override;
	GENESPLICERMODULE_API uint32 GetFaceCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint32> GetFaceVertexLayoutIndices(uint16 MeshIndex, uint32 FaceIndex) const override;
	GENESPLICERMODULE_API uint32 GetVertexLayoutCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API FVertexLayout GetVertexLayout(uint16 MeshIndex, uint32 LayoutIndex) const override;
	GENESPLICERMODULE_API uint16 GetMaximumInfluencePerVertex(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API uint32 GetSkinWeightsCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetSkinWeightsValues(uint16 MeshIndex, uint32 VertexIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetSkinWeightsJointIndices(uint16 MeshIndex, uint32 VertexIndex) const override;
	GENESPLICERMODULE_API uint16 GetBlendShapeTargetCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API uint16 GetBlendShapeChannelIndex(uint16 MeshIndex, uint16 BlendShapeTargetIndex) const override;
	GENESPLICERMODULE_API uint32 GetBlendShapeTargetDeltaCount(uint16 MeshIndex, uint16 BlendShapeTargetIndex) const override;
	GENESPLICERMODULE_API FVector GetBlendShapeTargetDelta(uint16 MeshIndex, uint16 BlendShapeTargetIndex, uint32 DeltaIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetBlendShapeTargetDeltaXs(uint16 MeshIndex, uint16 BlendShapeTargetIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetBlendShapeTargetDeltaYs(uint16 MeshIndex, uint16 BlendShapeTargetIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetBlendShapeTargetDeltaZs(uint16 MeshIndex, uint16 BlendShapeTargetIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint32> GetBlendShapeTargetVertexIndices(uint16 MeshIndex, uint16 BlendShapeTargetIndex) const override;
	// Machine Learned Behavior
	GENESPLICERMODULE_API uint16 GetMLControlCount() const override;
	GENESPLICERMODULE_API FString GetMLControlName(uint16 Index) const override;
	GENESPLICERMODULE_API uint16 GetNeuralNetworkCount() const override;
	GENESPLICERMODULE_API uint16 GetNeuralNetworkIndexListCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetNeuralNetworkIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API uint16 GetMeshRegionCount(uint16 MeshIndex) const override;
	GENESPLICERMODULE_API FString GetMeshRegionName(uint16 MeshIndex, uint16 RegionIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetNeuralNetworkIndicesForMeshRegion(uint16 MeshIndex, uint16 RegionIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetNeuralNetworkInputIndices(uint16 NetIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetNeuralNetworkOutputIndices(uint16 NetIndex) const override;
	GENESPLICERMODULE_API uint16 GetNeuralNetworkLayerCount(uint16 NetIndex) const override;
	GENESPLICERMODULE_API EActivationFunction GetNeuralNetworkLayerActivationFunction(uint16 NetIndex, uint16 LayerIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetNeuralNetworkLayerActivationFunctionParameters(uint16 NetIndex, uint16 LayerIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetNeuralNetworkLayerBiases(uint16 NetIndex, uint16 LayerIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetNeuralNetworkLayerWeights(uint16 NetIndex, uint16 LayerIndex) const override;
	// JointBehaviorMetadataReader
	GENESPLICERMODULE_API ETranslationRepresentation GetJointTranslationRepresentation(uint16 JointIndex) const override;
	GENESPLICERMODULE_API ERotationRepresentation GetJointRotationRepresentation(uint16 JointIndex) const override;
	GENESPLICERMODULE_API EScaleRepresentation GetJointScaleRepresentation(uint16 JointIndex) const override;
	// RBFBehavior
	GENESPLICERMODULE_API uint16 GetRBFPoseCount() const override;
	GENESPLICERMODULE_API FString GetRBFPoseName(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFPoseJointOutputIndices(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFPoseBlendShapeChannelOutputIndices(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFPoseAnimatedMapOutputIndices(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetRBFPoseJointOutputValues(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API float GetRBFPoseScale(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API uint16 GetRBFPoseControlCount() const override;
	GENESPLICERMODULE_API FString GetRBFPoseControlName(uint16 PoseControlIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFPoseInputControlIndices(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFPoseOutputControlIndices(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetRBFPoseOutputControlWeights(uint16 PoseIndex) const override;
	GENESPLICERMODULE_API uint16 GetRBFSolverCount() const override;
	GENESPLICERMODULE_API uint16 GetRBFSolverIndexListCount() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFSolverIndicesForLOD(uint16 LOD) const override;
	GENESPLICERMODULE_API FString GetRBFSolverName(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFSolverRawControlIndices(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetRBFSolverPoseIndices(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetRBFSolverRawControlValues(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API ERBFSolverType GetRBFSolverType(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API float GetRBFSolverRadius(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API EAutomaticRadius GetRBFSolverAutomaticRadius(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API float GetRBFSolverWeightThreshold(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API ERBFDistanceMethod GetRBFSolverDistanceMethod(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API ERBFNormalizeMethod GetRBFSolverNormalizeMethod(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API ERBFFunctionType GetRBFSolverFunctionType(uint16 SolverIndex) const override;
	GENESPLICERMODULE_API ETwistAxis GetRBFSolverTwistAxis(uint16 SolverIndex) const override;
	// TwistSwingBehavior
	GENESPLICERMODULE_API uint16 GetTwistCount() const override;
	GENESPLICERMODULE_API ETwistAxis GetTwistSetupTwistAxis(uint16 TwistIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetTwistInputControlIndices(uint16 TwistIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetTwistOutputJointIndices(uint16 TwistIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetTwistBlendWeights(uint16 TwistIndex) const override;
	GENESPLICERMODULE_API uint16 GetSwingCount() const override;
	GENESPLICERMODULE_API ETwistAxis GetSwingSetupTwistAxis(uint16 SwingIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetSwingInputControlIndices(uint16 SwingIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetSwingOutputJointIndices(uint16 SwingIndex) const override;
	GENESPLICERMODULE_API TArrayView<const float> GetSwingBlendWeights(uint16 SwingIndex) const override;
	// MachineLearnedBehaviorExtReader
	GENESPLICERMODULE_API uint16 GetMLTypeCount() const override;
	GENESPLICERMODULE_API uint16 GetMLOperationSetCount(uint16 MLTypeIndex) const override;
	GENESPLICERMODULE_API uint16 GetMLOperationCount(uint16 MLTypeIndex, uint16 MLOperationSetIndex) const override;
	GENESPLICERMODULE_API EMachineLearnedBehaviorOperationType GetMLOperationType(uint16 MLTypeIndex, uint16 MLOperationSetIndex, uint16 MLOperationIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint32> GetMLOperationParameters(uint16 MLTypeIndex, uint16 MLOperationSetIndex, uint16 MLOperationIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLOperationDependencyOperationSetIndices(uint16 MLTypeIndex, uint16 MLOperationSetIndex, uint16 MLOperationIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLOperationDependencyOperationIndices(uint16 MLTypeIndex, uint16 MLOperationSetIndex, uint16 MLOperationIndex) const override;
	GENESPLICERMODULE_API uint16 GetMLOperationIndexListCount(uint16 MLTypeIndex, uint16 MLOperationSetIndex) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLOperationIndicesForLOD(uint16 MLTypeIndex, uint16 MLOperationSetIndex, uint16 LOD) const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLJointsInputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLJointsOutputIndices() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLJointsParameterKeys() const override;
	GENESPLICERMODULE_API TArrayView<const uint16> GetMLJointsParameterValues() const override;

	// Reader
	GENESPLICERMODULE_API void Unload(EDNADataLayer Layer) override;

	GENESPLICERMODULE_API const FDNAConfig& GetConfig() const override;

private:
	friend class FGeneSplicer;
	dna::Reader* Unwrap() const override;

private:
	TUniquePtr<IDNAReader> ReaderPtr;

};
