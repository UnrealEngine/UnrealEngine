// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosClothingSimulationCrossClothConstraints.h"
#include "ChaosCloth/ChaosClothPrivate.h"
#include "ChaosCloth/ChaosClothingSimulationCloth.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDUnilateralTetConstraints.h"
#include "Chaos/SoftsEvolution.h"
#include "Chaos/SoftsSolverParticlesRange.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace Chaos
{
	bool FClothingSimulationCrossClothConstraints::FSpringSet::IsActive(const FClothingSimulationSolver& Solver) const
	{
		return SourceCloth && TargetCloth &&
			SourceCloth->GetParticleRangeId(&Solver) != INDEX_NONE && (int32)SourceCloth->GetLODIndex(&Solver) == LODIndex &&
			TargetCloth->GetParticleRangeId(&Solver) != INDEX_NONE && (int32)TargetCloth->GetLODIndex(&Solver) == LODIndex;
	}

	FClothingSimulationCrossClothConstraints::FClothingSimulationCrossClothConstraints(TConstArrayView<FClothingSimulationCrossClothCollections> CrossClothCollections)
	{
		using namespace Softs;
		for (const FClothingSimulationCrossClothCollections& Collections : CrossClothCollections)
		{
			for (int32 LODIndex = 0; LODIndex < Collections.LODCollections.Num(); ++LODIndex)
			{
				const TSharedRef<const FManagedArrayCollection>& LODCollection = Collections.LODCollections[LODIndex];
				const FEmbeddedSpringCrossCollectionFacade SpringFacade(*LODCollection, NAME_None);  // The indices point into the cloths' own collections, no group dependency here
				const FCollectionPropertyConstFacade Properties(LODCollection);
				if (!SpringFacade.IsValid() || !Properties.IsValid())
				{
					continue;
				}

				for (int32 SetIndex = 0; SetIndex < SpringFacade.GetNumSpringConstraints(); ++SetIndex)
				{
					// Like the cloth constraints, a set only simulates when its enabling property exists
					const FEmbeddedSpringCrossCollectionConstraintFacade ConstraintFacade = SpringFacade.GetSpringConstraintConst(SetIndex);
					const FString& ConstraintName = ConstraintFacade.GetConstraintName();
					const FUintVector2 EndPointNumIndices = ConstraintFacade.GetConstraintEndPointNumIndices();
					const bool bIsVertexVertex = (EndPointNumIndices == FUintVector2(1, 1));
					const bool bIsVertexFace = (EndPointNumIndices == FUintVector2(1, 3));
					const bool bIsVertexSpring = bIsVertexVertex
						&& FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, FXPBDVertexConstraints::ConstraintNameBase)
						&& FXPBDVertexConstraints::IsEnabled(Properties, ConstraintName);
					const bool bIsVertexFaceSpring = bIsVertexFace
						&& FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, FXPBDVertexFaceConstraints::ConstraintNameBase)
						&& FXPBDVertexFaceConstraints::IsEnabled(Properties, ConstraintName);
					const bool bIsRepulsion = bIsVertexFace
						&& FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, FPBDVertexFaceRepulsionConstraints::ConstraintNameBase)
						&& FPBDVertexFaceRepulsionConstraints::IsEnabled(Properties, ConstraintName);
					if (!bIsVertexSpring && !bIsVertexFaceSpring && !bIsRepulsion)
					{
						continue;
					}

					const FClothingSimulationCloth* const SourceCloth = Collections.GuidToCloth.FindRef(ConstraintFacade.GetSourceCollectionGuid());
					const FClothingSimulationCloth* const TargetCloth = Collections.GuidToCloth.FindRef(ConstraintFacade.GetTargetCollectionGuid());
					if (!SourceCloth || !TargetCloth || SourceCloth == TargetCloth)
					{
						continue;
					}

					FSpringSet& SpringSet = SpringSets.AddDefaulted_GetRef();
					SpringSet.SourceCloth = SourceCloth;
					SpringSet.TargetCloth = TargetCloth;
					SpringSet.LODIndex = LODIndex;
					SpringSet.Collection = LODCollection;
					SpringSet.SetIndex = SetIndex;
				}
			}
		}
	}

	FClothingSimulationCrossClothConstraints::~FClothingSimulationCrossClothConstraints() = default;

	void FClothingSimulationCrossClothConstraints::RegisterRules(Softs::FEvolution& Evolution, const FClothingSimulationSolver& Solver)
	{
		using namespace Softs;
		for (FSpringSet& SpringSet : SpringSets)
		{
			// Ranges exist for every LOD up front, the evolution only runs the rules while both are active
			const int32 SourceRangeId = SpringSet.SourceCloth->GetParticleRangeId(&Solver, SpringSet.LODIndex);
			const int32 TargetRangeId = SpringSet.TargetCloth->GetParticleRangeId(&Solver, SpringSet.LODIndex);
			if (SourceRangeId == INDEX_NONE || TargetRangeId == INDEX_NONE)
			{
				continue;
			}

			// Build the constraints between the two ranges, at initialization like the cloth constraints so rest states come from the rest positions
			const FSolverParticlesRange& SourceParticles = Evolution.GetSoftBodyParticles(SourceRangeId);
			const FSolverParticlesRange& TargetParticles = Evolution.GetSoftBodyParticles(TargetRangeId);
			const FEmbeddedSpringCrossCollectionConstraintFacade ConstraintFacade = FEmbeddedSpringCrossCollectionFacade(*SpringSet.Collection, NAME_None).GetSpringConstraintConst(SpringSet.SetIndex);
			const FCollectionPropertyConstFacade Properties(SpringSet.Collection.ToSharedRef());
			const FString& ConstraintName = ConstraintFacade.GetConstraintName();

			// The indices point into other collections, stale ones (e.g. a piece re-imported with fewer vertices) would read outside the ranges
			auto AreIndicesInRange = [](TConstArrayView<TArray<int32>> Indices, int32 RangeSize)
				{
					for (const TArray<int32>& SpringIndices : Indices)
					{
						for (const int32 Index : SpringIndices)
						{
							if (Index < 0 || Index >= RangeSize)
							{
								return false;
							}
						}
					}
					return true;
				};
			if (!AreIndicesInRange(ConstraintFacade.GetSourceIndexConst(), SourceParticles.GetRangeSize()) ||
				!AreIndicesInRange(ConstraintFacade.GetTargetIndexConst(), TargetParticles.GetRangeSize()))
			{
				UE_LOGF(LogChaosCloth, Warning, "Cross cloth constraint set '%ls' skipped, its indices don't match the cloths' particle counts.", *ConstraintName);
				continue;
			}

			if (FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, FXPBDVertexConstraints::ConstraintNameBase))
			{
				SpringSet.VertexSprings = MakeUnique<FXPBDVertexConstraints>(SourceParticles, TargetParticles, Properties, ConstraintFacade);
			}
			else if (FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintName, FXPBDVertexFaceConstraints::ConstraintNameBase))
			{
				SpringSet.VertexFaceSprings = MakeUnique<FXPBDVertexFaceConstraints>(SourceParticles, TargetParticles, Properties, ConstraintFacade);
			}
			else
			{
				SpringSet.Repulsion = MakeUnique<FPBDVertexFaceRepulsionConstraints>(SourceParticles, TargetParticles, Properties, ConstraintFacade);
			}

			FSpringSet* const SpringSetPtr = &SpringSet;  // SpringSets is never resized after construction
			Evolution.AddPostInitialGuessCrossSoftBodyInit(SourceRangeId, TargetRangeId,
				[SpringSetPtr](const FSolverParticlesRange& /*SourceParticles*/, const FSolverParticlesRange& /*TargetParticles*/, const FSolverReal /*Dt*/)
				{
					if (SpringSetPtr->VertexSprings)
					{
						SpringSetPtr->VertexSprings->Init();
					}
					else if (SpringSetPtr->VertexFaceSprings)
					{
						SpringSetPtr->VertexFaceSprings->Init();
					}
				});
			Evolution.AddPerIterationPBDCrossSoftBodyConstraintRule(SourceRangeId, TargetRangeId,
				[SpringSetPtr](FSolverParticlesRange& InSourceParticles, FSolverParticlesRange& InTargetParticles, const FSolverReal Dt)
				{
					if (SpringSetPtr->VertexSprings)
					{
						SpringSetPtr->VertexSprings->Apply(InSourceParticles, InTargetParticles, Dt);
					}
					else if (SpringSetPtr->VertexFaceSprings)
					{
						SpringSetPtr->VertexFaceSprings->Apply(InSourceParticles, InTargetParticles, Dt);
					}
					else if (SpringSetPtr->Repulsion)
					{
						SpringSetPtr->Repulsion->Apply(InSourceParticles, InTargetParticles, Dt);
					}
				});
		}
	}
}
