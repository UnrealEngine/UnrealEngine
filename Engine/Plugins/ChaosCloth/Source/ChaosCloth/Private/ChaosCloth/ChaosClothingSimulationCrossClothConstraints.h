// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/PBDSoftsEvolutionFwd.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

struct FManagedArrayCollection;

namespace Chaos
{
	class FClothingSimulationCloth;
	class FClothingSimulationSolver;
	struct FClothingSimulationCrossClothCollections;

	namespace Softs
	{
		class FXPBDVertexConstraints;
		class FXPBDVertexFaceConstraints;
		class FPBDVertexFaceRepulsionConstraints;
	}

	/**
	 * Constraints between two cloths simulated by the same solver (e.g. outfit pieces): vertex-vertex and vertex-face springs, and one sided vertex-face repulsion.
	 * Each set becomes the matching cloth constraint class built between the two cloths' particle ranges, registered as cross soft body rules on the evolution
	 * so that it runs inside the PBD iteration loop after each cloth's own constraints and before collisions.
	 * Sets are read from cross cloth collections using the cross collection embedded spring schema, i.e. with a cloth GUID pair per set (see FOutfitCrossClothSprings).
	 */
	class FClothingSimulationCrossClothConstraints final
	{
	public:
		struct FSpringSet
		{
			const FClothingSimulationCloth* SourceCloth = nullptr;
			const FClothingSimulationCloth* TargetCloth = nullptr;
			int32 LODIndex = INDEX_NONE;
			// Authoring data, the constraints are built once the particle ranges exist in RegisterRules
			TSharedPtr<const FManagedArrayCollection> Collection;
			int32 SetIndex = INDEX_NONE;
			// The constraints, one of the three is set by RegisterRules according to the set type
			TUniquePtr<Softs::FXPBDVertexConstraints> VertexSprings;
			TUniquePtr<Softs::FXPBDVertexFaceConstraints> VertexFaceSprings;
			TUniquePtr<Softs::FPBDVertexFaceRepulsionConstraints> Repulsion;

			/** Return whether both cloths currently simulate the LOD this set was authored for. */
			bool IsActive(const FClothingSimulationSolver& Solver) const;
		};

		/** Each entry's sets resolve their GUIDs against that entry's cloths only, the spring indices being local to each cloth's own simulation vertices. */
		explicit FClothingSimulationCrossClothConstraints(TConstArrayView<FClothingSimulationCrossClothCollections> CrossClothCollections);

		~FClothingSimulationCrossClothConstraints();

		/** Build each set's constraints between the two cloths' particle ranges for the set's LOD and register them as cross soft body rules. Must outlive the evolution rules. */
		void RegisterRules(Softs::FEvolution& Evolution, const FClothingSimulationSolver& Solver);

		const TArray<FSpringSet>& GetSpringSets() const { return SpringSets; }

	private:
		TArray<FSpringSet> SpringSets;
	};
}
