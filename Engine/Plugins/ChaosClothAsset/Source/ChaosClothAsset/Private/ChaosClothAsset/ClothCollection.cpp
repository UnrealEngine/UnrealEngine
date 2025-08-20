// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothCollection.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/ClothCollectionAttribute.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace UE::Chaos::ClothAsset::Private
{
	// Lods Group
	static const TArray<FName> LodsGroupAttributes =
	{
		ClothCollectionAttribute::PhysicsAssetSoftObjectPathName,
		ClothCollectionAttribute::SkeletalMeshSoftObjectPathName,
		ClothCollectionAttribute::ReferenceBoneName,
	};

	// Solvers Group
	static const TArray<FName> SolverGroupAttributes =
	{
		ClothCollectionAttribute::SolverGravity,
		ClothCollectionAttribute::SolverAirDamping,
		ClothCollectionAttribute::SolverSubSteps,
		ClothCollectionAttribute::SolverTimeStep,
	};

	// Fabrics Group
	static const TArray<FName> SimFabricGroupAttributes =
	{
		ClothCollectionAttribute::FabricBendingStiffness,
		ClothCollectionAttribute::FabricBucklingStiffness,
		ClothCollectionAttribute::FabricStretchStiffness,
		ClothCollectionAttribute::FabricBucklingRatio,
		ClothCollectionAttribute::FabricDensity,
		ClothCollectionAttribute::FabricFriction,
		ClothCollectionAttribute::FabricDamping,
		ClothCollectionAttribute::FabricPressure,
		ClothCollectionAttribute::FabricLayer,
		ClothCollectionAttribute::FabricCollisionThickness,
	};

	// Seam Group
	static const TArray<FName> SeamsGroupAttributes =
	{
		ClothCollectionAttribute::SeamStitchStart,
		ClothCollectionAttribute::SeamStitchEnd
	};

	// Seam Stitches Group
	static const TArray<FName> SeamStitchesGroupAttributes =
	{
		ClothCollectionAttribute::SeamStitch2DEndIndices,
		ClothCollectionAttribute::SeamStitch3DIndex
	};

	// Sim Patterns Group
	static const TArray<FName> SimPatternsGroupAttributes =
	{ 
		ClothCollectionAttribute::SimVertices2DStart,
		ClothCollectionAttribute::SimVertices2DEnd,
		ClothCollectionAttribute::SimFacesStart,
		ClothCollectionAttribute::SimFacesEnd,
		ClothCollectionAttribute::SimPatternFabric,
		
	};

	// Render Patterns Group
	static const TArray<FName> RenderPatternsGroupAttributes =
	{
		ClothCollectionAttribute::RenderVerticesStart,
		ClothCollectionAttribute::RenderVerticesEnd,
		ClothCollectionAttribute::RenderFacesStart,
		ClothCollectionAttribute::RenderFacesEnd,
		ClothCollectionAttribute::RenderDeformerNumInfluences,
		ClothCollectionAttribute::RenderMaterialSoftObjectPathName
	};

	// Sim Faces Group
	static const TArray<FName> SimFacesGroupAttributes =
	{
		ClothCollectionAttribute::SimIndices2D,
		ClothCollectionAttribute::SimIndices3D
	};

	// Sim Vertices 2D Group
	static const TArray<FName> SimVertices2DGroupAttributes =
	{
		ClothCollectionAttribute::SimPosition2D,
		ClothCollectionAttribute::SimVertex3DLookup,
	};

	// Sim Vertices 3D Group
	// NOTE: if you add anything here, you need to implement how to merge it 
	// in CollectionClothSeamFacade. Otherwise, the data in the lowest vertex index 
	// will survive and the other data will be lost whenever seams are added.
	static const TArray<FName> SimVertices3DGroupAttributes =
	{
		ClothCollectionAttribute::SimPosition3D,
		ClothCollectionAttribute::PreResizedSimPosition3D,
		ClothCollectionAttribute::SimNormal,
		ClothCollectionAttribute::SimBoneIndices,
		ClothCollectionAttribute::SimBoneWeights,
		ClothCollectionAttribute::SimVertex2DLookup,
		ClothCollectionAttribute::SeamStitchLookup,
		ClothCollectionAttribute::SimCustomResizingBlend,
	};

	//~ Sim Morph Targets Group
	static const TArray<FName> SimMorphTargetsGroupAttributes =
	{
		ClothCollectionAttribute::SimMorphTargetName,
		ClothCollectionAttribute::SimMorphTargetVerticesStart,
		ClothCollectionAttribute::SimMorphTargetVerticesEnd,
	};

	//~ Sim Morph Targets Vertices Group
	static const TArray<FName> SimMorphTargetVerticesGroupAttributes =
	{
		ClothCollectionAttribute::SimMorphTargetPositionDelta,
		ClothCollectionAttribute::SimMorphTargetTangentZDelta,
		ClothCollectionAttribute::SimMorphTargetSimVertex3DIndex,
	};

	// Render Faces Group
	static const TArray<FName> RenderFacesGroupAttributes =
	{
		ClothCollectionAttribute::RenderIndices,
	};

	// Render Vertices Group
	static const TArray<FName> RenderVerticesGroupAttributes =
	{
		ClothCollectionAttribute::RenderPosition,
		ClothCollectionAttribute::RenderNormal,
		ClothCollectionAttribute::RenderTangentU,
		ClothCollectionAttribute::RenderTangentV,
		ClothCollectionAttribute::RenderUVs,
		ClothCollectionAttribute::RenderColor,
		ClothCollectionAttribute::RenderBoneIndices,
		ClothCollectionAttribute::RenderBoneWeights,
		ClothCollectionAttribute::RenderDeformerPositionBaryCoordsAndDist,
		ClothCollectionAttribute::RenderDeformerNormalBaryCoordsAndDist,
		ClothCollectionAttribute::RenderDeformerTangentBaryCoordsAndDist,
		ClothCollectionAttribute::RenderDeformerSimIndices3D,
		ClothCollectionAttribute::RenderDeformerWeight,
		ClothCollectionAttribute::RenderDeformerSkinningBlend,
		ClothCollectionAttribute::RenderCustomResizingBlend,
	};

	//~ Group Resizing Group
	static const TArray<FName> GroupResizingGroupAttributes =
	{
		ClothCollectionAttribute::CustomResizingRegionSet,
		ClothCollectionAttribute::CustomResizingRegionType
	};

	// All fixed attributes for this collection
	static const TMap<FName, TArray<FName>> FixedAttributeNamesMap =
	{
		{ ClothCollectionGroup::Lods, LodsGroupAttributes },
		{ ClothCollectionGroup::Seams, SeamsGroupAttributes },
		{ ClothCollectionGroup::SeamStitches, SeamStitchesGroupAttributes },
		{ ClothCollectionGroup::SimPatterns, SimPatternsGroupAttributes },
		{ ClothCollectionGroup::RenderPatterns, RenderPatternsGroupAttributes },
		{ ClothCollectionGroup::SimFaces, SimFacesGroupAttributes },
		{ ClothCollectionGroup::SimVertices2D, SimVertices2DGroupAttributes },
		{ ClothCollectionGroup::SimVertices3D, SimVertices3DGroupAttributes },
		{ ClothCollectionGroup::SimMorphTargets, SimMorphTargetsGroupAttributes },
		{ ClothCollectionGroup::SimMorphTargetVertices, SimMorphTargetVerticesGroupAttributes },
		{ ClothCollectionGroup::RenderFaces, RenderFacesGroupAttributes },
		{ ClothCollectionGroup::RenderVertices, RenderVerticesGroupAttributes },
		{ ClothCollectionGroup::Fabrics, SimFabricGroupAttributes },
		{ ClothCollectionGroup::Solvers, SolverGroupAttributes },
		{ ClothCollectionGroup::CustomResizingRegions, GroupResizingGroupAttributes },
	};

	// All paintable attributes for this collection
	static const TMap<FName, TArray<FName>> UserAccessibleAttributeNamesMap =
	{
		{ ClothCollectionGroup::SimVertices3D, { ClothCollectionAttribute::SimCustomResizingBlend } },  // Can be painted if required
		{ ClothCollectionGroup::RenderVertices, { ClothCollectionAttribute::RenderDeformerSkinningBlend, ClothCollectionAttribute::RenderCustomResizingBlend } },  // Can be painted if required
	};
}  // End namespace UE::Chaos::ClothAsset::Private

namespace UE::Chaos::ClothAsset
{
	template<typename T UE_REQUIRES_DEFINITION(std::is_same_v<T, FManagedArrayCollection> || std::is_same_v<T, const FManagedArrayCollection>)>
	FConstClothCollection::FConstClothCollection(const TSharedRef<T>& InManagedArrayCollection, TProtectedInit)
		: ManagedArrayCollection(InManagedArrayCollection)
	{
		// LODs Group
		PhysicsAssetSoftObjectPathName = ManagedArrayCollection->FindAttribute<FSoftObjectPath>(ClothCollectionAttribute::PhysicsAssetSoftObjectPathName, ClothCollectionGroup::Lods);
		SkeletalMeshSoftObjectPathName = ManagedArrayCollection->FindAttribute<FSoftObjectPath>(ClothCollectionAttribute::SkeletalMeshSoftObjectPathName, ClothCollectionGroup::Lods);
		ReferenceBoneName = ManagedArrayCollection->FindAttribute<FName>(ClothCollectionAttribute::ReferenceBoneName, ClothCollectionGroup::Lods);

		// Solvers Group
		SolverGravity = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::SolverGravity, ClothCollectionGroup::Solvers);
		SolverAirDamping = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::SolverAirDamping, ClothCollectionGroup::Solvers);
		SolverSubSteps = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SolverSubSteps, ClothCollectionGroup::Solvers);
		SolverTimeStep = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::SolverTimeStep, ClothCollectionGroup::Solvers);

		// Seam Group
		SeamStitchStart = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SeamStitchStart, ClothCollectionGroup::Seams);
		SeamStitchEnd = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SeamStitchEnd, ClothCollectionGroup::Seams);

		// Seam Stitches Group
		SeamStitch2DEndIndices = ManagedArrayCollection->FindAttribute<FIntVector2>(ClothCollectionAttribute::SeamStitch2DEndIndices, ClothCollectionGroup::SeamStitches);
		SeamStitch3DIndex = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SeamStitch3DIndex, ClothCollectionGroup::SeamStitches);

		// Sim Patterns Group
		SimVertices2DStart = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimVertices2DStart, ClothCollectionGroup::SimPatterns);
		SimVertices2DEnd = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimVertices2DEnd, ClothCollectionGroup::SimPatterns);
		SimFacesStart = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimFacesStart, ClothCollectionGroup::SimPatterns);
		SimFacesEnd = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimFacesEnd, ClothCollectionGroup::SimPatterns);
		SimPatternFabric = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimPatternFabric, ClothCollectionGroup::SimPatterns);

		// Render Patterns Group
		RenderVerticesStart = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::RenderVerticesStart, ClothCollectionGroup::RenderPatterns);
		RenderVerticesEnd = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::RenderVerticesEnd, ClothCollectionGroup::RenderPatterns);
		RenderFacesStart = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::RenderFacesStart, ClothCollectionGroup::RenderPatterns);
		RenderFacesEnd = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::RenderFacesEnd, ClothCollectionGroup::RenderPatterns);
		RenderDeformerNumInfluences = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::RenderDeformerNumInfluences, ClothCollectionGroup::RenderPatterns);
		RenderMaterialSoftObjectPathName = ManagedArrayCollection->FindAttribute<FSoftObjectPath>(ClothCollectionAttribute::RenderMaterialSoftObjectPathName, ClothCollectionGroup::RenderPatterns);

		//~ Fabric Group
		FabricBendingStiffness = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::FabricBendingStiffness, ClothCollectionGroup::Fabrics);
		FabricBucklingStiffness = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::FabricBucklingStiffness, ClothCollectionGroup::Fabrics);
		FabricStretchStiffness = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::FabricStretchStiffness, ClothCollectionGroup::Fabrics);
		FabricBucklingRatio = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::FabricBucklingRatio, ClothCollectionGroup::Fabrics);
		FabricDensity = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::FabricDensity, ClothCollectionGroup::Fabrics);
		FabricFriction = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::FabricFriction, ClothCollectionGroup::Fabrics);
		FabricDamping = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::FabricDamping, ClothCollectionGroup::Fabrics);
		FabricPressure = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::FabricPressure, ClothCollectionGroup::Fabrics);
		FabricLayer = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::FabricLayer, ClothCollectionGroup::Fabrics);
		FabricCollisionThickness = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::FabricCollisionThickness, ClothCollectionGroup::Fabrics);

		// Sim Faces Group
		SimIndices2D = ManagedArrayCollection->FindAttribute<FIntVector3>(ClothCollectionAttribute::SimIndices2D, ClothCollectionGroup::SimFaces);
		SimIndices3D = ManagedArrayCollection->FindAttribute<FIntVector3>(ClothCollectionAttribute::SimIndices3D, ClothCollectionGroup::SimFaces);

		// Sim Vertices 2D Group
		SimPosition2D = ManagedArrayCollection->FindAttribute<FVector2f>(ClothCollectionAttribute::SimPosition2D, ClothCollectionGroup::SimVertices2D);
		SimVertex3DLookup = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimVertex3DLookup, ClothCollectionGroup::SimVertices2D);

		// Sim Vertices 3D Group
		SimPosition3D = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::SimPosition3D, ClothCollectionGroup::SimVertices3D);
		PreResizedSimPosition3D = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::PreResizedSimPosition3D, ClothCollectionGroup::SimVertices3D);
		SimNormal = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::SimNormal, ClothCollectionGroup::SimVertices3D);
		SimBoneIndices = ManagedArrayCollection->FindAttribute<TArray<int32>>(ClothCollectionAttribute::SimBoneIndices, ClothCollectionGroup::SimVertices3D);
		SimBoneWeights = ManagedArrayCollection->FindAttribute<TArray<float>>(ClothCollectionAttribute::SimBoneWeights, ClothCollectionGroup::SimVertices3D);
		TetherKinematicIndex = ManagedArrayCollection->FindAttribute<TArray<int32>>(ClothCollectionAttribute::TetherKinematicIndex, ClothCollectionGroup::SimVertices3D);
		TetherReferenceLength = ManagedArrayCollection->FindAttribute<TArray<float>>(ClothCollectionAttribute::TetherReferenceLength, ClothCollectionGroup::SimVertices3D);
		SimVertex2DLookup = ManagedArrayCollection->FindAttribute<TArray<int32>>(ClothCollectionAttribute::SimVertex2DLookup, ClothCollectionGroup::SimVertices3D);
		SeamStitchLookup = ManagedArrayCollection->FindAttribute<TArray<int32>>(ClothCollectionAttribute::SeamStitchLookup, ClothCollectionGroup::SimVertices3D);
		SimCustomResizingBlend = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::SimCustomResizingBlend, ClothCollectionGroup::SimVertices3D);

		// Sim Morph Targets Group
		SimMorphTargetName = ManagedArrayCollection->FindAttribute<FString>(ClothCollectionAttribute::SimMorphTargetName, ClothCollectionGroup::SimMorphTargets);
		SimMorphTargetVerticesStart = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimMorphTargetVerticesStart, ClothCollectionGroup::SimMorphTargets);
		SimMorphTargetVerticesEnd = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimMorphTargetVerticesEnd, ClothCollectionGroup::SimMorphTargets);

		// Sim Morph Targets Vertices Group
		SimMorphTargetPositionDelta = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::SimMorphTargetPositionDelta, ClothCollectionGroup::SimMorphTargetVertices);
		SimMorphTargetTangentZDelta = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::SimMorphTargetTangentZDelta, ClothCollectionGroup::SimMorphTargetVertices);
		SimMorphTargetSimVertex3DIndex = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::SimMorphTargetSimVertex3DIndex, ClothCollectionGroup::SimMorphTargetVertices);

		// Render Faces Group
		RenderIndices = ManagedArrayCollection->FindAttribute<FIntVector3>(ClothCollectionAttribute::RenderIndices, ClothCollectionGroup::RenderFaces);

		// Render Vertices Group
		RenderPosition = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::RenderPosition, ClothCollectionGroup::RenderVertices);
		RenderNormal = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::RenderNormal, ClothCollectionGroup::RenderVertices);
		RenderTangentU = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::RenderTangentU, ClothCollectionGroup::RenderVertices);
		RenderTangentV = ManagedArrayCollection->FindAttribute<FVector3f>(ClothCollectionAttribute::RenderTangentV, ClothCollectionGroup::RenderVertices);
		RenderUVs = ManagedArrayCollection->FindAttribute<TArray<FVector2f>>(ClothCollectionAttribute::RenderUVs, ClothCollectionGroup::RenderVertices);
		RenderColor = ManagedArrayCollection->FindAttribute<FLinearColor>(ClothCollectionAttribute::RenderColor, ClothCollectionGroup::RenderVertices);
		RenderBoneIndices = ManagedArrayCollection->FindAttribute<TArray<int32>>(ClothCollectionAttribute::RenderBoneIndices, ClothCollectionGroup::RenderVertices);
		RenderBoneWeights = ManagedArrayCollection->FindAttribute<TArray<float>>(ClothCollectionAttribute::RenderBoneWeights, ClothCollectionGroup::RenderVertices);
		RenderDeformerPositionBaryCoordsAndDist = ManagedArrayCollection->FindAttribute<TArray<FVector4f>>(ClothCollectionAttribute::RenderDeformerPositionBaryCoordsAndDist, ClothCollectionGroup::RenderVertices);
		RenderDeformerNormalBaryCoordsAndDist = ManagedArrayCollection->FindAttribute<TArray<FVector4f>>(ClothCollectionAttribute::RenderDeformerNormalBaryCoordsAndDist, ClothCollectionGroup::RenderVertices);
		RenderDeformerTangentBaryCoordsAndDist = ManagedArrayCollection->FindAttribute<TArray<FVector4f>>(ClothCollectionAttribute::RenderDeformerTangentBaryCoordsAndDist, ClothCollectionGroup::RenderVertices);
		RenderDeformerSimIndices3D = ManagedArrayCollection->FindAttribute<TArray<FIntVector3>>(ClothCollectionAttribute::RenderDeformerSimIndices3D, ClothCollectionGroup::RenderVertices);
		RenderDeformerWeight = ManagedArrayCollection->FindAttribute<TArray<float>>(ClothCollectionAttribute::RenderDeformerWeight, ClothCollectionGroup::RenderVertices);
		RenderDeformerSkinningBlend = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::RenderDeformerSkinningBlend, ClothCollectionGroup::RenderVertices);
		RenderCustomResizingBlend = ManagedArrayCollection->FindAttribute<float>(ClothCollectionAttribute::RenderCustomResizingBlend, ClothCollectionGroup::RenderVertices);

		// Group Resizing Group
		CustomResizingRegionSet = ManagedArrayCollection->FindAttribute<FString>(ClothCollectionAttribute::CustomResizingRegionSet, ClothCollectionGroup::CustomResizingRegions);
		CustomResizingRegionType = ManagedArrayCollection->FindAttribute<int32>(ClothCollectionAttribute::CustomResizingRegionType, ClothCollectionGroup::CustomResizingRegions);
	}

	FConstClothCollection::FConstClothCollection(const TSharedRef<const FManagedArrayCollection>& InManagedArrayCollection)
		: FConstClothCollection(InManagedArrayCollection, TProtectedInit{})
	{
	}

	bool FConstClothCollection::IsValid(EClothCollectionExtendedSchemas OptionalSchemas) const
	{
		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::CookedOnly))
		{
			// Sim Morph Targets Group
			return
				SimMorphTargetName &&
				SimMorphTargetVerticesStart &&
				SimMorphTargetVerticesEnd &&

				// Sim Morph Target Vertices Group
				SimMorphTargetPositionDelta &&
				SimMorphTargetTangentZDelta &&
				SimMorphTargetSimVertex3DIndex &&

				// Sim Vertices 3D Group
				PreResizedSimPosition3D;
		}

		return
			// LODs Group
			PhysicsAssetSoftObjectPathName &&
			SkeletalMeshSoftObjectPathName &&
			ReferenceBoneName &&

			// Solvers Group
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Solvers) ||
				(SolverGravity &&
					SolverAirDamping &&
					SolverSubSteps &&
					SolverTimeStep)) &&

			// Seam Group
			SeamStitchStart &&
			SeamStitchEnd &&

			// Seam Stitches Group
			SeamStitch2DEndIndices &&
			SeamStitch3DIndex &&

			// Sim Patterns Group
			SimVertices2DStart &&
			SimVertices2DEnd &&
			SimFacesStart &&
			SimFacesEnd &&
			SimPatternFabric &&


			// Render Patterns Group
			RenderVerticesStart &&
			RenderVerticesEnd &&
			RenderFacesStart &&
			RenderFacesEnd &&
			RenderMaterialSoftObjectPathName &&
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::RenderDeformer) ||
				RenderDeformerNumInfluences) &&

			// Sim Faces Group
			SimIndices2D &&
			SimIndices3D &&

			// Fabrics Group
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Fabrics) ||
				(FabricBendingStiffness &&
					FabricBucklingStiffness &&
					FabricStretchStiffness &&
					FabricBucklingRatio &&
					FabricDensity &&
					FabricFriction &&
					FabricDamping &&
					FabricPressure &&
					FabricLayer &&
					FabricCollisionThickness)) &&

			// Sim Vertices 2D Group
			SimPosition2D &&
			SimVertex3DLookup &&

			// Sim Vertices 3D Group
			SimPosition3D &&
			SimNormal &&
			SimBoneIndices &&
			SimBoneWeights &&
			TetherKinematicIndex &&
			TetherReferenceLength &&
			SimVertex2DLookup &&
			SeamStitchLookup &&
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Resizing) ||
				(SimCustomResizingBlend && PreResizedSimPosition3D)) &&

			// Sim Morph Targets Group
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::SimMorphTargets) ||
				(SimMorphTargetName &&
					SimMorphTargetVerticesStart &&
					SimMorphTargetVerticesEnd)) &&

			// Sim Morph Target Vertices Group
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::SimMorphTargets) ||
				(SimMorphTargetPositionDelta &&
					SimMorphTargetTangentZDelta &&
					SimMorphTargetSimVertex3DIndex)) &&

			// Render Faces Group
			RenderIndices &&

			// Render Vertices Group
			RenderPosition &&
			RenderNormal &&
			RenderTangentU &&
			RenderTangentV &&
			RenderUVs &&
			RenderColor &&
			RenderBoneIndices &&
			RenderBoneWeights &&
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::RenderDeformer) ||
				(RenderDeformerPositionBaryCoordsAndDist &&
				RenderDeformerNormalBaryCoordsAndDist &&
				RenderDeformerTangentBaryCoordsAndDist &&
				RenderDeformerSimIndices3D &&
				RenderDeformerWeight &&
				RenderDeformerSkinningBlend)) &&
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Resizing) ||
				RenderCustomResizingBlend) &&
				
			// Group Resizing Group
			(!EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Resizing) ||
				(CustomResizingRegionSet &&
					CustomResizingRegionType));
	}

	FClothCollection::FClothCollection(const TSharedRef<FManagedArrayCollection>& InManagedArrayCollection)
		: FConstClothCollection(InManagedArrayCollection, TProtectedInit{})
	{
	}

	void FClothCollection::DefineSchema(EClothCollectionExtendedSchemas OptionalSchemas)
	{
		using namespace UE::Chaos::ClothAsset::Private;

		// Dependencies
		constexpr bool bSaved = true;
		constexpr bool bAllowCircularDependency = true;
		FManagedArrayCollection::FConstructionParameters SeamStitchesDependency(ClothCollectionGroup::SeamStitches, bSaved, bAllowCircularDependency);
		FManagedArrayCollection::FConstructionParameters RenderFacesDependency(ClothCollectionGroup::RenderFaces, bSaved, bAllowCircularDependency);
		FManagedArrayCollection::FConstructionParameters RenderVerticesDependency(ClothCollectionGroup::RenderVertices, bSaved, bAllowCircularDependency);
		FManagedArrayCollection::FConstructionParameters SimFacesDependency(ClothCollectionGroup::SimFaces, bSaved, bAllowCircularDependency);
		FManagedArrayCollection::FConstructionParameters SimFabricsDependency(ClothCollectionGroup::Fabrics, bSaved, bAllowCircularDependency);
		FManagedArrayCollection::FConstructionParameters SimVertices2DDependency(ClothCollectionGroup::SimVertices2D, bSaved, bAllowCircularDependency);
		FManagedArrayCollection::FConstructionParameters SimVertices3DDependency(ClothCollectionGroup::SimVertices3D, bSaved, bAllowCircularDependency);  // Any attribute with this dependency must handle welding and splitting in FCollectionClothSeamFacade
		FManagedArrayCollection::FConstructionParameters SimMorphTargetVerticesDependency(ClothCollectionGroup::SimMorphTargetVertices, bSaved, bAllowCircularDependency);

		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::CookedOnly))
		{
			// Special case: only define cooked schema.

			// Sim Morph Targets Group
			SimMorphTargetName = &GetManagedArrayCollection()->AddAttribute<FString>(ClothCollectionAttribute::SimMorphTargetName, ClothCollectionGroup::SimMorphTargets);
			SimMorphTargetVerticesStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimMorphTargetVerticesStart, ClothCollectionGroup::SimMorphTargets);
			SimMorphTargetVerticesEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimMorphTargetVerticesEnd, ClothCollectionGroup::SimMorphTargets);

			// Sim Morph Target Vertices Group
			SimMorphTargetPositionDelta = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SimMorphTargetPositionDelta, ClothCollectionGroup::SimMorphTargetVertices);
			SimMorphTargetTangentZDelta = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SimMorphTargetTangentZDelta, ClothCollectionGroup::SimMorphTargetVertices);
			SimMorphTargetSimVertex3DIndex = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimMorphTargetSimVertex3DIndex, ClothCollectionGroup::SimMorphTargetVertices);
			
			// Sim Vertices 3D Group
			PreResizedSimPosition3D = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::PreResizedSimPosition3D, ClothCollectionGroup::SimVertices3D);

			return;
		}

		// LODs Group
		PhysicsAssetSoftObjectPathName = &GetManagedArrayCollection()->AddAttribute<FSoftObjectPath>(ClothCollectionAttribute::PhysicsAssetSoftObjectPathName, ClothCollectionGroup::Lods);
		SkeletalMeshSoftObjectPathName = &GetManagedArrayCollection()->AddAttribute<FSoftObjectPath>(ClothCollectionAttribute::SkeletalMeshSoftObjectPathName, ClothCollectionGroup::Lods);
		ReferenceBoneName = &GetManagedArrayCollection()->AddAttribute<FName>(ClothCollectionAttribute::ReferenceBoneName, ClothCollectionGroup::Lods);

		// Solvers Group
		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Solvers))
		{
			SolverGravity = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SolverGravity, ClothCollectionGroup::Solvers);
			SolverAirDamping = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::SolverAirDamping, ClothCollectionGroup::Solvers);
			SolverSubSteps = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SolverSubSteps, ClothCollectionGroup::Solvers);
			SolverTimeStep = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::SolverTimeStep, ClothCollectionGroup::Solvers);
		}

		// Seams Group
		SeamStitchStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SeamStitchStart, ClothCollectionGroup::Seams, SeamStitchesDependency);
		SeamStitchEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SeamStitchEnd, ClothCollectionGroup::Seams, SeamStitchesDependency);

		// Seam Stitches Group
		SeamStitch2DEndIndices = &GetManagedArrayCollection()->AddAttribute<FIntVector2>(ClothCollectionAttribute::SeamStitch2DEndIndices, ClothCollectionGroup::SeamStitches, SimVertices2DDependency);
		SeamStitch3DIndex = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SeamStitch3DIndex, ClothCollectionGroup::SeamStitches, SimVertices3DDependency);

		// Sim Patterns Group
		SimVertices2DStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimVertices2DStart, ClothCollectionGroup::SimPatterns, SimVertices2DDependency);
		SimVertices2DEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimVertices2DEnd, ClothCollectionGroup::SimPatterns, SimVertices2DDependency);
		SimFacesStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimFacesStart, ClothCollectionGroup::SimPatterns, SimFacesDependency);
		SimFacesEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimFacesEnd, ClothCollectionGroup::SimPatterns, SimFacesDependency);
		SimPatternFabric = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimPatternFabric, ClothCollectionGroup::SimPatterns, SimFabricsDependency);

		// Render Patterns Group
		RenderVerticesStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::RenderVerticesStart, ClothCollectionGroup::RenderPatterns, RenderVerticesDependency);
		RenderVerticesEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::RenderVerticesEnd, ClothCollectionGroup::RenderPatterns, RenderVerticesDependency);
		RenderFacesStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::RenderFacesStart, ClothCollectionGroup::RenderPatterns, RenderFacesDependency);
		RenderFacesEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::RenderFacesEnd, ClothCollectionGroup::RenderPatterns, RenderFacesDependency);
		RenderMaterialSoftObjectPathName = &GetManagedArrayCollection()->AddAttribute<FSoftObjectPath>(ClothCollectionAttribute::RenderMaterialSoftObjectPathName, ClothCollectionGroup::RenderPatterns);

		//~ Fabric Group
		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Fabrics))
		{
			FabricBendingStiffness = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::FabricBendingStiffness, ClothCollectionGroup::Fabrics);
			FabricBucklingStiffness = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::FabricBucklingStiffness, ClothCollectionGroup::Fabrics);
			FabricStretchStiffness = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::FabricStretchStiffness, ClothCollectionGroup::Fabrics);
			FabricBucklingRatio = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::FabricBucklingRatio, ClothCollectionGroup::Fabrics);
			FabricDensity = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::FabricDensity, ClothCollectionGroup::Fabrics);
			FabricFriction = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::FabricFriction, ClothCollectionGroup::Fabrics);
			FabricDamping = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::FabricDamping, ClothCollectionGroup::Fabrics);
			FabricPressure = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::FabricPressure, ClothCollectionGroup::Fabrics);
			FabricLayer = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::FabricLayer, ClothCollectionGroup::Fabrics);
			FabricCollisionThickness = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::FabricCollisionThickness, ClothCollectionGroup::Fabrics);
		}

		// Sim Faces Group
		SimIndices2D = &GetManagedArrayCollection()->AddAttribute<FIntVector3>(ClothCollectionAttribute::SimIndices2D, ClothCollectionGroup::SimFaces, SimVertices2DDependency);
		SimIndices3D = &GetManagedArrayCollection()->AddAttribute<FIntVector3>(ClothCollectionAttribute::SimIndices3D, ClothCollectionGroup::SimFaces, SimVertices3DDependency);

		// Sim Vertices 2D Group
		SimPosition2D = &GetManagedArrayCollection()->AddAttribute<FVector2f>(ClothCollectionAttribute::SimPosition2D, ClothCollectionGroup::SimVertices2D);
		SimVertex3DLookup = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimVertex3DLookup, ClothCollectionGroup::SimVertices2D, SimVertices3DDependency);

		// Sim Vertices 3D Group
		SimPosition3D = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SimPosition3D, ClothCollectionGroup::SimVertices3D);
		SimNormal = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SimNormal, ClothCollectionGroup::SimVertices3D);
		SimBoneIndices = &GetManagedArrayCollection()->AddAttribute<TArray<int32>>(ClothCollectionAttribute::SimBoneIndices, ClothCollectionGroup::SimVertices3D);
		SimBoneWeights = &GetManagedArrayCollection()->AddAttribute<TArray<float>>(ClothCollectionAttribute::SimBoneWeights, ClothCollectionGroup::SimVertices3D);
		TetherKinematicIndex = &GetManagedArrayCollection()->AddAttribute<TArray<int32>>(ClothCollectionAttribute::TetherKinematicIndex, ClothCollectionGroup::SimVertices3D, SimVertices3DDependency);
		TetherReferenceLength = &GetManagedArrayCollection()->AddAttribute<TArray<float>>(ClothCollectionAttribute::TetherReferenceLength, ClothCollectionGroup::SimVertices3D);
		SimVertex2DLookup = &GetManagedArrayCollection()->AddAttribute<TArray<int32>>(ClothCollectionAttribute::SimVertex2DLookup, ClothCollectionGroup::SimVertices3D, SimVertices2DDependency);
		SeamStitchLookup = &GetManagedArrayCollection()->AddAttribute<TArray<int32>>(ClothCollectionAttribute::SeamStitchLookup, ClothCollectionGroup::SimVertices3D, SeamStitchesDependency);

		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::SimMorphTargets))
		{
			// Sim Morph Targets Group
			SimMorphTargetName = &GetManagedArrayCollection()->AddAttribute<FString>(ClothCollectionAttribute::SimMorphTargetName, ClothCollectionGroup::SimMorphTargets);
			SimMorphTargetVerticesStart = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimMorphTargetVerticesStart, ClothCollectionGroup::SimMorphTargets, SimMorphTargetVerticesDependency);
			SimMorphTargetVerticesEnd = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimMorphTargetVerticesEnd, ClothCollectionGroup::SimMorphTargets, SimMorphTargetVerticesDependency);

			// Sim Morph Target Vertices Group
			SimMorphTargetPositionDelta = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SimMorphTargetPositionDelta, ClothCollectionGroup::SimMorphTargetVertices);
			SimMorphTargetTangentZDelta = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::SimMorphTargetTangentZDelta, ClothCollectionGroup::SimMorphTargetVertices);
			SimMorphTargetSimVertex3DIndex = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::SimMorphTargetSimVertex3DIndex, ClothCollectionGroup::SimMorphTargetVertices, SimVertices3DDependency);
		}

		// Render Faces Group
		RenderIndices = &GetManagedArrayCollection()->AddAttribute<FIntVector3>(ClothCollectionAttribute::RenderIndices, ClothCollectionGroup::RenderFaces, RenderVerticesDependency);

		// Render Vertices Group
		RenderPosition = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::RenderPosition, ClothCollectionGroup::RenderVertices);
		RenderNormal = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::RenderNormal, ClothCollectionGroup::RenderVertices);
		RenderTangentU = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::RenderTangentU, ClothCollectionGroup::RenderVertices);
		RenderTangentV = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::RenderTangentV, ClothCollectionGroup::RenderVertices);
		RenderUVs = &GetManagedArrayCollection()->AddAttribute<TArray<FVector2f>>(ClothCollectionAttribute::RenderUVs, ClothCollectionGroup::RenderVertices);
		RenderColor = &GetManagedArrayCollection()->AddAttribute<FLinearColor>(ClothCollectionAttribute::RenderColor, ClothCollectionGroup::RenderVertices);
		RenderBoneIndices = &GetManagedArrayCollection()->AddAttribute<TArray<int32>>(ClothCollectionAttribute::RenderBoneIndices, ClothCollectionGroup::RenderVertices);
		RenderBoneWeights = &GetManagedArrayCollection()->AddAttribute<TArray<float>>(ClothCollectionAttribute::RenderBoneWeights, ClothCollectionGroup::RenderVertices);

		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::RenderDeformer))
		{
			// Render Patterns Group
			RenderDeformerNumInfluences = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::RenderDeformerNumInfluences, ClothCollectionGroup::RenderPatterns);

			// Render Vertices Group
			RenderDeformerPositionBaryCoordsAndDist = &GetManagedArrayCollection()->AddAttribute<TArray<FVector4f>>(ClothCollectionAttribute::RenderDeformerPositionBaryCoordsAndDist, ClothCollectionGroup::RenderVertices);
			RenderDeformerNormalBaryCoordsAndDist = &GetManagedArrayCollection()->AddAttribute<TArray<FVector4f>>(ClothCollectionAttribute::RenderDeformerNormalBaryCoordsAndDist, ClothCollectionGroup::RenderVertices);
			RenderDeformerTangentBaryCoordsAndDist = &GetManagedArrayCollection()->AddAttribute<TArray<FVector4f>>(ClothCollectionAttribute::RenderDeformerTangentBaryCoordsAndDist, ClothCollectionGroup::RenderVertices);
			RenderDeformerSimIndices3D = &GetManagedArrayCollection()->AddAttribute<TArray<FIntVector3>>(ClothCollectionAttribute::RenderDeformerSimIndices3D, ClothCollectionGroup::RenderVertices, SimVertices3DDependency);
			RenderDeformerWeight = &GetManagedArrayCollection()->AddAttribute<TArray<float>>(ClothCollectionAttribute::RenderDeformerWeight, ClothCollectionGroup::RenderVertices);
			RenderDeformerSkinningBlend = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::RenderDeformerSkinningBlend, ClothCollectionGroup::RenderVertices);
		}
		
		if (EnumHasAnyFlags(OptionalSchemas, EClothCollectionExtendedSchemas::Resizing))
		{
			// Sim Vertices 3D Group
			SimCustomResizingBlend = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::SimCustomResizingBlend, ClothCollectionGroup::SimVertices3D);
			PreResizedSimPosition3D = &GetManagedArrayCollection()->AddAttribute<FVector3f>(ClothCollectionAttribute::PreResizedSimPosition3D, ClothCollectionGroup::SimVertices3D);

			// Render Vertices Group
			RenderCustomResizingBlend = &GetManagedArrayCollection()->AddAttribute<float>(ClothCollectionAttribute::RenderCustomResizingBlend, ClothCollectionGroup::RenderVertices);

			// Group Resizing Group
			CustomResizingRegionSet = &GetManagedArrayCollection()->AddAttribute<FString>(ClothCollectionAttribute::CustomResizingRegionSet, ClothCollectionGroup::CustomResizingRegions);
			CustomResizingRegionType = &GetManagedArrayCollection()->AddAttribute<int32>(ClothCollectionAttribute::CustomResizingRegionType, ClothCollectionGroup::CustomResizingRegions);
		}
	}

	void FClothCollection::PostSerialize(const FArchive& Ar)
	{
		if (Ar.IsLoading())
		{
			auto ConvertStringToSoftObjectPath = [](const TManagedArray<FString>& StringArray, TManagedArray<FSoftObjectPath>& SoftObjectPathArray)
				{
					check(StringArray.Num() == SoftObjectPathArray.Num());
					for (int32 Index = 0; Index < StringArray.Num(); ++Index)
					{
						SoftObjectPathArray[Index] = FSoftObjectPath(StringArray[Index]);
						SoftObjectPathArray[Index].PreSavePath(); // This will fixup the path with redirects.
					}
				};

			// PhysicsAssetPathName -> PhysicsAssetSoftObjectPathName
			if (const TManagedArray<FString>* const InPhysicsAssetPathArray = ManagedArrayCollection->FindAttributeTyped<FString>(ClothCollectionAttribute::PhysicsAssetPathName, ClothCollectionGroup::Lods))
			{
				if (!PhysicsAssetSoftObjectPathName)
				{
					PhysicsAssetSoftObjectPathName = &GetManagedArrayCollection()->AddAttribute<FSoftObjectPath>(ClothCollectionAttribute::PhysicsAssetSoftObjectPathName, ClothCollectionGroup::Lods);
				}
				ConvertStringToSoftObjectPath(*InPhysicsAssetPathArray, *GetPhysicsAssetSoftObjectPathName());
				GetManagedArrayCollection()->RemoveAttribute(ClothCollectionAttribute::PhysicsAssetPathName, ClothCollectionGroup::Lods);
			}

			// SkeletalMeshPathName -> SkeletalMeshSoftObjectPathName
			if (const TManagedArray<FString>* const InSkeletalMeshPathName = ManagedArrayCollection->FindAttributeTyped<FString>(ClothCollectionAttribute::SkeletalMeshPathName, ClothCollectionGroup::Lods))
			{
				if (!SkeletalMeshSoftObjectPathName)
				{
					SkeletalMeshSoftObjectPathName = &GetManagedArrayCollection()->AddAttribute<FSoftObjectPath>(ClothCollectionAttribute::SkeletalMeshSoftObjectPathName, ClothCollectionGroup::Lods);
				}
				ConvertStringToSoftObjectPath(*InSkeletalMeshPathName, *GetSkeletalMeshSoftObjectPathName());
				GetManagedArrayCollection()->RemoveAttribute(ClothCollectionAttribute::SkeletalMeshPathName, ClothCollectionGroup::Lods);
			}

			// RenderMaterialPathName -> RenderMaterialSoftObjectPathName
			if (const TManagedArray<FString>* const InRenderMaterialPathName = ManagedArrayCollection->FindAttributeTyped<FString>(ClothCollectionAttribute::RenderMaterialPathName, ClothCollectionGroup::RenderPatterns))
			{
				if (!RenderMaterialSoftObjectPathName)
				{
					RenderMaterialSoftObjectPathName = &GetManagedArrayCollection()->AddAttribute<FSoftObjectPath>(ClothCollectionAttribute::RenderMaterialSoftObjectPathName, ClothCollectionGroup::RenderPatterns);
				}
				ConvertStringToSoftObjectPath(*InRenderMaterialPathName, *GetRenderMaterialSoftObjectPathName());
				GetManagedArrayCollection()->RemoveAttribute(ClothCollectionAttribute::RenderMaterialPathName, ClothCollectionGroup::RenderPatterns);
			}

			// Add ReferenceBoneName attribute if other LODs group attributes are defined.
			if (PhysicsAssetSoftObjectPathName && SkeletalMeshSoftObjectPathName && !ReferenceBoneName)
			{
				ReferenceBoneName = &GetManagedArrayCollection()->AddAttribute<FName>(ClothCollectionAttribute::ReferenceBoneName, ClothCollectionGroup::Lods);
			}
		}
	}

	int32 FConstClothCollection::GetNumElements(const FName& GroupName) const
	{
		return ManagedArrayCollection->NumElements(GroupName);
	}

	int32 FConstClothCollection::GetNumElements(const TManagedArray<int32>* StartArray, const TManagedArray<int32>* EndArray, int32 ArrayIndex) const
	{
		if (StartArray && StartArray->GetConstArray().IsValidIndex(ArrayIndex) &&
			EndArray && EndArray->GetConstArray().IsValidIndex(ArrayIndex))
		{
			const int32 Start = (*StartArray)[ArrayIndex];
			const int32 End = (*EndArray)[ArrayIndex];
			if (Start != INDEX_NONE && End != INDEX_NONE)
			{
				return End - Start + 1;
			}
			checkf(Start == End, TEXT("Only one boundary of the range is set to INDEX_NONE, when both should."));
		}
		return 0;
	}

	void FClothCollection::SetNumElements(int32 InNumElements, const FName& GroupName)
	{
		check(InNumElements >= 0);
		
		const int32 NumElements = GetManagedArrayCollection()->NumElements(GroupName);

		if (const int32 Delta = InNumElements - NumElements)
		{
			if (Delta > 0)
			{
				GetManagedArrayCollection()->AddElements(Delta, GroupName);
			}
			else
			{
				GetManagedArrayCollection()->RemoveElements(GroupName, -Delta, InNumElements);
			}
		}
	}

	int32 FClothCollection::SetNumElements(int32 InNumElements, const FName& GroupName, TManagedArray<int32>* StartArray, TManagedArray<int32>* EndArray, int32 ArrayIndex)
	{
		check(InNumElements >= 0);

		check(StartArray && StartArray->GetConstArray().IsValidIndex(ArrayIndex));
		check(EndArray && EndArray->GetConstArray().IsValidIndex(ArrayIndex));

		int32& Start = (*StartArray)[ArrayIndex];
		int32& End = (*EndArray)[ArrayIndex];
		check(Start != INDEX_NONE || End == INDEX_NONE);  // Best to avoid situations where only one boundary of the range is set to INDEX_NONE

		const int32 NumElements = (Start == INDEX_NONE) ? 0 : End - Start + 1;

		if (const int32 Delta = InNumElements - NumElements)
		{
			if (Delta > 0)
			{
				// Find a previous valid index range to insert after when the range is empty
				auto ComputeEnd = [&EndArray, ArrayIndex]()->int32
				{
					for (int32 Index = ArrayIndex; Index >= 0; --Index)
					{
						if ((*EndArray)[Index] != INDEX_NONE)
						{
							return (*EndArray)[Index];
						}
					}
					return INDEX_NONE;
				};

				// Grow the array
				const int32 Position = ComputeEnd() + 1;
				GetManagedArrayCollection()->InsertElements(Delta, Position, GroupName);

				// Update Start/End
				if (!NumElements)
				{
					Start = Position;
				}
				End = Start + InNumElements - 1;
			}
			else
			{
				// Shrink the array
				const int32 Position = Start + InNumElements;
				GetManagedArrayCollection()->RemoveElements(GroupName, -Delta, Position);

				// Update Start/End
				if (InNumElements)
				{
					End = Position - 1;
				}
				else
				{
					End = Start = INDEX_NONE;  // It is important to set the start & end to INDEX_NONE so that they never get automatically re-indexed by the managed array collection
				}
			}
		}
		return Start;
	}

	void FClothCollection::RemoveElements(const FName& Group, const TArray<int32>& SortedDeletionList)
	{
		GetManagedArrayCollection()->RemoveElements(Group, SortedDeletionList);
	}

	void FClothCollection::RemoveElements(const FName& GroupName, const TArray<int32>& SortedDeletionList, TManagedArray<int32>* StartArray, TManagedArray<int32>* EndArray, int32 ArrayIndex)
	{
		if (SortedDeletionList.IsEmpty())
		{
			return;
		}

		check(StartArray && StartArray->GetConstArray().IsValidIndex(ArrayIndex));
		check(EndArray && EndArray->GetConstArray().IsValidIndex(ArrayIndex));

		int32& Start = (*StartArray)[ArrayIndex];
		int32& End = (*EndArray)[ArrayIndex];
		check(Start != INDEX_NONE && End != INDEX_NONE);

		const int32 OrigStart = Start;
		const int32 OrigNumElements = End - Start + 1;

		check(SortedDeletionList[0] >= Start);
		check(SortedDeletionList.Last() <= End);
		check(OrigNumElements >= SortedDeletionList.Num());

		GetManagedArrayCollection()->RemoveElements(GroupName, SortedDeletionList);

		if (SortedDeletionList.Num() == OrigNumElements)
		{
			Start = End = INDEX_NONE;
		}
		else
		{
			const int32 NewNumElements = OrigNumElements - SortedDeletionList.Num();
			const int32 NewEnd = OrigStart + NewNumElements - 1;
			check(Start == OrigStart || Start == INDEX_NONE);
			check(End == NewEnd || End == INDEX_NONE);
			Start = OrigStart;
			End = NewEnd;
		}
	}

	/*static*/ int32 FConstClothCollection::GetElementsOffset(const TManagedArray<int32>* StartArray, int32 BaseElementIndex, int32 ElementIndex)
	{
		while ((*StartArray)[BaseElementIndex] == INDEX_NONE && BaseElementIndex < ElementIndex)
		{
			++BaseElementIndex;
		}
		return (*StartArray)[ElementIndex] - (*StartArray)[BaseElementIndex];
	}

	/*static*/ int32 FConstClothCollection::GetArrayIndexForContainedElement(
		const TManagedArray<int32>* StartArray,
		const TManagedArray<int32>* EndArray,
		int32 ElementIndex)
	{
		for (int32 ArrayIndex = 0; ArrayIndex < StartArray->Num(); ++ArrayIndex)
		{
			if (ElementIndex >= (*StartArray)[ArrayIndex] && ElementIndex <= (*EndArray)[ArrayIndex])
			{
				return ArrayIndex;
			}
		}
		return INDEX_NONE;
	}

	/*static*/ int32 FConstClothCollection::GetNumSubElements(
		const TManagedArray<int32>* StartArray,
		const TManagedArray<int32>* EndArray,
		const TManagedArray<int32>* StartSubArray,
		const TManagedArray<int32>* EndSubArray,
		int32 ArrayIndex)
	{
		const TTuple<int32, int32> StartEnd = GetSubElementsStartEnd(StartArray, EndArray, StartSubArray, EndSubArray, ArrayIndex);
		const int32 Start = StartEnd.Get<0>();
		const int32 End = StartEnd.Get<1>();
		if (Start != INDEX_NONE && End != INDEX_NONE)
		{
			return End - Start + 1;
		}
		checkf(Start == End, TEXT("Only one boundary of the range is set to INDEX_NONE, when both should."));
		return 0;
	}

	template<bool bStart, bool bEnd>
	/*static*/ TTuple<int32, int32> FConstClothCollection::GetSubElementsStartEnd(
		const TManagedArray<int32>* StartArray,
		const TManagedArray<int32>* EndArray,
		const TManagedArray<int32>* StartSubArray,
		const TManagedArray<int32>* EndSubArray,
		int32 ArrayIndex)
	{
		int32 Start = INDEX_NONE;  // Find Start and End indices for the entire LOD minding empty patterns on the way
		int32 End = INDEX_NONE;

		if (StartArray && StartArray->GetConstArray().IsValidIndex(ArrayIndex) &&
			EndArray && EndArray->GetConstArray().IsValidIndex(ArrayIndex))
		{
			const int32 SubStart = (*StartArray)[ArrayIndex];
			const int32 SubEnd = (*EndArray)[ArrayIndex];

			if (SubStart != INDEX_NONE && SubEnd != INDEX_NONE)
			{
				for (int32 SubIndex = SubStart; SubIndex <= SubEnd; ++SubIndex)
				{
					if (bStart && (*StartSubArray)[SubIndex] != INDEX_NONE)
					{
						Start = (Start == INDEX_NONE) ? (*StartSubArray)[SubIndex] : FMath::Min(Start, (*StartSubArray)[SubIndex]);
					}
					if (bEnd && (*EndSubArray)[SubIndex] != INDEX_NONE)
					{
						End = (End == INDEX_NONE) ? (*EndSubArray)[SubIndex] : FMath::Max(End, (*EndSubArray)[SubIndex]);
					}
				}
			}
			else
			{
				checkf(SubStart == SubEnd, TEXT("Only one boundary of the range is set to INDEX_NONE, when both should."));
			}
		}
		return TTuple<int32, int32>(Start, End);
	}
	template CHAOSCLOTHASSET_API TTuple<int32, int32> FConstClothCollection::GetSubElementsStartEnd<true, false>(const TManagedArray<int32>* StartArray, const TManagedArray<int32>* EndArray, const TManagedArray<int32>* StartSubArray, const TManagedArray<int32>* EndSubArray, int32 ArrayIndex);
	template CHAOSCLOTHASSET_API TTuple<int32, int32> FConstClothCollection::GetSubElementsStartEnd<false, true>(const TManagedArray<int32>* StartArray, const TManagedArray<int32>* EndArray, const TManagedArray<int32>* StartSubArray, const TManagedArray<int32>* EndSubArray, int32 ArrayIndex);
	template CHAOSCLOTHASSET_API TTuple<int32, int32> FConstClothCollection::GetSubElementsStartEnd<true, true>(const TManagedArray<int32>* StartArray, const TManagedArray<int32>* EndArray, const TManagedArray<int32>* StartSubArray, const TManagedArray<int32>* EndSubArray, int32 ArrayIndex);

	template<typename T UE_REQUIRES_DEFINITION(TIsUserAttributeType<T>::Value)>
	TArray<FName> FConstClothCollection::GetUserDefinedAttributeNames(const FName& GroupName) const
	{
		using namespace UE::Chaos::ClothAsset::Private;

		TArray<FName> UserDefinedAttributeNames;

		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))  // Also checks that the group name is a recognized group name
		{
			const TArray<FName> AttributeNames = ManagedArrayCollection->AttributeNames(GroupName);

			for (const FName& AttributeName : AttributeNames)
			{
				if (!FixedAttributeNames->Contains(AttributeName) && ManagedArrayCollection->FindAttributeTyped<T>(AttributeName, GroupName))
				{
					UserDefinedAttributeNames.Add(AttributeName);
				}
			}
		}

		return UserDefinedAttributeNames;
	}
	template CHAOSCLOTHASSET_API TArray<FName> FConstClothCollection::GetUserDefinedAttributeNames<bool>(const FName& GroupName) const;
	template CHAOSCLOTHASSET_API TArray<FName> FConstClothCollection::GetUserDefinedAttributeNames<int32>(const FName& GroupName) const;
	template CHAOSCLOTHASSET_API TArray<FName> FConstClothCollection::GetUserDefinedAttributeNames<float>(const FName& GroupName) const;
	template CHAOSCLOTHASSET_API TArray<FName> FConstClothCollection::GetUserDefinedAttributeNames<FVector3f>(const FName& GroupName) const;
	template CHAOSCLOTHASSET_API TArray<FName> FConstClothCollection::GetUserDefinedAttributeNames<TArray<int32>>(const FName& GroupName) const;

	template<typename T UE_REQUIRES_DEFINITION(TIsUserAttributeType<T>::Value)>
	TManagedArray<T>* FClothCollection::FindOrAddUserDefinedAttribute(const FName& Name, const FName& GroupName, const FName& GroupDependency)
	{
		using namespace UE::Chaos::ClothAsset::Private;
		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))
		{
			// Only allow adding to known groups. Do not allow adding a name reserved as a fixed attribute.
			if (!FixedAttributeNames->Contains(Name))
			{
				return GetManagedArrayCollection()->FindOrAddAttributeTyped<T>(Name, GroupName, FManagedArrayCollection::FConstructionParameters(GroupDependency));
			}
		}
		if (const TArray<FName>* const UserAccessibleAttributeNames = UserAccessibleAttributeNamesMap.Find(GroupName))
		{
			// Paintable attribute can only be found, not created (they are part of the schema)
			if (UserAccessibleAttributeNames->Contains(Name))
			{
				return GetManagedArrayCollection()->FindAttributeTyped<T>(Name, GroupName);
			}
		}
		return nullptr;
	}
	template CHAOSCLOTHASSET_API TManagedArray<bool>* FClothCollection::FindOrAddUserDefinedAttribute<bool>(const FName& Name, const FName& GroupName, const FName& GroupDependency);
	template CHAOSCLOTHASSET_API TManagedArray<int32>* FClothCollection::FindOrAddUserDefinedAttribute<int32>(const FName& Name, const FName& GroupName, const FName& GroupDependency);
	template CHAOSCLOTHASSET_API TManagedArray<float>* FClothCollection::FindOrAddUserDefinedAttribute<float>(const FName& Name, const FName& GroupName, const FName& GroupDependency);
	template CHAOSCLOTHASSET_API TManagedArray<FVector3f>* FClothCollection::FindOrAddUserDefinedAttribute<FVector3f>(const FName& Name, const FName& GroupName, const FName& GroupDependency);
	template CHAOSCLOTHASSET_API TManagedArray<TArray<int32>>* FClothCollection::FindOrAddUserDefinedAttribute<TArray<int32>>(const FName& Name, const FName& GroupName, const FName& GroupDependency);

	void FClothCollection::RemoveUserDefinedAttribute(const FName& Name, const FName& GroupName)
	{
		using namespace UE::Chaos::ClothAsset::Private;
		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))
		{
			// User defined attributes are only allowed in known group names. Do not allow removing fixed attributes through this method.
			if (!FixedAttributeNames->Contains(Name))
			{
				GetManagedArrayCollection()->RemoveAttribute(Name, GroupName);
			}
		}
	}

	template<typename T UE_REQUIRES_DEFINITION(TIsUserAttributeType<T>::Value)>
	bool FConstClothCollection::HasUserDefinedAttribute(const FName& Name, const FName& GroupName) const
	{
		using namespace UE::Chaos::ClothAsset::Private;
		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))
		{
			// User defined attributes are only allowed in known group names.
			if (!FixedAttributeNames->Contains(Name))
			{
				return ManagedArrayCollection->FindAttributeTyped<T>(Name, GroupName) != nullptr;
			}
		}
		if (const TArray<FName>* const UserAccessibleAttributeNames = UserAccessibleAttributeNamesMap.Find(GroupName))
		{
			// Paintable attribute can only be found, not created (they are part of the schema)
			if (UserAccessibleAttributeNames->Contains(Name))
			{
				return ManagedArrayCollection->FindAttributeTyped<T>(Name, GroupName) != nullptr;
			}
		}
		return false;
	}
	template CHAOSCLOTHASSET_API bool FConstClothCollection::HasUserDefinedAttribute<bool>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API bool FConstClothCollection::HasUserDefinedAttribute<int32>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API bool FConstClothCollection::HasUserDefinedAttribute<float>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API bool FConstClothCollection::HasUserDefinedAttribute<FVector3f>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API bool FConstClothCollection::HasUserDefinedAttribute<TArray<int32>>(const FName& Name, const FName& GroupName) const;

	template<typename T UE_REQUIRES_DEFINITION(TIsUserAttributeType<T>::Value)>
	const TManagedArray<T>* FConstClothCollection::GetUserDefinedAttribute(const FName& Name, const FName& GroupName) const
	{
		using namespace UE::Chaos::ClothAsset::Private;
		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))
		{
			// User defined attributes are only allowed in known group names.
			if (!FixedAttributeNames->Contains(Name))
			{
				return ManagedArrayCollection->FindAttributeTyped<T>(Name, GroupName);
			}
		}
		if (const TArray<FName>* const UserAccessibleAttributeNames = UserAccessibleAttributeNamesMap.Find(GroupName))
		{
			// Paintable attribute can only be found, not created (they are part of the schema)
			if (UserAccessibleAttributeNames->Contains(Name))
			{
				return ManagedArrayCollection->FindAttributeTyped<T>(Name, GroupName);
			}
		}
		return nullptr;
	}
	template CHAOSCLOTHASSET_API const TManagedArray<bool>* FConstClothCollection::GetUserDefinedAttribute<bool>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API const TManagedArray<int32>* FConstClothCollection::GetUserDefinedAttribute<int32>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API const TManagedArray<float>* FConstClothCollection::GetUserDefinedAttribute<float>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API const TManagedArray<FVector3f>* FConstClothCollection::GetUserDefinedAttribute<FVector3f>(const FName& Name, const FName& GroupName) const;
	template CHAOSCLOTHASSET_API const TManagedArray<TArray<int32>>* FConstClothCollection::GetUserDefinedAttribute<TArray<int32>>(const FName& Name, const FName& GroupName) const;

	template<typename T UE_REQUIRES_DEFINITION(TIsUserAttributeType<T>::Value)>
	TManagedArray<T>* FClothCollection::GetUserDefinedAttribute(const FName& Name, const FName& GroupName)
	{
		using namespace UE::Chaos::ClothAsset::Private;
		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))
		{
			// User defined attributes are only allowed in known group names.
			if (!FixedAttributeNames->Contains(Name))
			{
				return GetManagedArrayCollection()->FindAttributeTyped<T>(Name, GroupName);
			}
		}
		if (const TArray<FName>* const UserAccessibleAttributeNames = UserAccessibleAttributeNamesMap.Find(GroupName))
		{
			// Paintable attribute can only be found, not created (they are part of the schema)
			if (UserAccessibleAttributeNames->Contains(Name))
			{
				return GetManagedArrayCollection()->FindAttributeTyped<T>(Name, GroupName);
			}
		}
		return nullptr;
	}
	template CHAOSCLOTHASSET_API TManagedArray<bool>* FClothCollection::GetUserDefinedAttribute<bool>(const FName& Name, const FName& GroupName);
	template CHAOSCLOTHASSET_API TManagedArray<int32>* FClothCollection::GetUserDefinedAttribute<int32>(const FName& Name, const FName& GroupName);
	template CHAOSCLOTHASSET_API TManagedArray<float>* FClothCollection::GetUserDefinedAttribute<float>(const FName& Name, const FName& GroupName);
	template CHAOSCLOTHASSET_API TManagedArray<FVector3f>* FClothCollection::GetUserDefinedAttribute<FVector3f>(const FName& Name, const FName& GroupName);
	template CHAOSCLOTHASSET_API TManagedArray<TArray<int32>>* FClothCollection::GetUserDefinedAttribute<TArray<int32>>(const FName& Name, const FName& GroupName);

	/*static*/ TArray<FName> FConstClothCollection::GetValidClothCollectionGroupName()
	{
		using namespace UE::Chaos::ClothAsset::Private;
		TArray<FName> ValidClothCollectionGroupName;
		FixedAttributeNamesMap.GetKeys(ValidClothCollectionGroupName);
		return ValidClothCollectionGroupName;
	}

	/*static*/ bool FConstClothCollection::IsValidClothCollectionGroupName(const FName& GroupName)
	{
		using namespace UE::Chaos::ClothAsset::Private;
		return FixedAttributeNamesMap.Contains(GroupName);
	}

	bool FConstClothCollection::IsValidUserDefinedAttributeName(const FName& Name, const FName& GroupName) const
	{
		using namespace UE::Chaos::ClothAsset::Private;
		if (const TArray<FName>* const FixedAttributeNames = FixedAttributeNamesMap.Find(GroupName))
		{
			// User defined attributes are only allowed in known group names and cannot be reserved by FixedAttributeNames.
			if (!FixedAttributeNames->Contains(Name))
			{
				return true;
			}
		}
		if (const TArray<FName>* const UserAccessibleAttributeNames = UserAccessibleAttributeNamesMap.Find(GroupName))
		{
			// Paintable attribute can only be found, not created (they are part of the schema)
			if (UserAccessibleAttributeNames->Contains(Name) && ManagedArrayCollection->HasAttribute(Name, GroupName))
			{
				return true;
			}
		}
		return false;
	}
} // End namespace UE::Chaos::ClothAsset
