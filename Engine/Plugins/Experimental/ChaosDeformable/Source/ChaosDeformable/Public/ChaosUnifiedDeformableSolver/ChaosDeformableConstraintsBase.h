// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointer.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/PBDSoftsEvolutionFwd.h"

namespace Chaos
{
	class FClothComplexColliders;

	namespace Softs
	{
		class FDeformableEvolution;
		enum class EDeformableType : uint8
		{
			None,
			Cloth,
			Flesh,
			CrossAsset,
		};
	}

	class FDeformableConstraintsBase
	{
	public:
		FDeformableConstraintsBase() = default;
		virtual ~FDeformableConstraintsBase() = default;

		// ---- Solver interface ----
		void InitializeStaticColor();
		// ---- End of Solver interface ----

		// ---- Debug functions ----
		TSharedPtr<Softs::FGaussSeidelMainConstraints> GetGSMainConstraint() { return GSMainConstraint; }
		// ---- End of debug functions ----

		virtual Softs::EDeformableType GetDeformableType() const = 0;

		template <typename T>
		T* Cast()
		{
			if (GetDeformableType() == T::Type)
			{
				return static_cast<T*>(this);
			}
			return nullptr;
		}

		template<typename T>
		const T* Cast() const
		{
			if (GetDeformableType() == T::Type)
			{
				return static_cast<const T*>(this);
			}
			return nullptr;
		}

	protected:
		Softs::FDeformableEvolution* Evolution = nullptr;

		int32 ParticleRangeId = INDEX_NONE;

		// Gauss-Seidel Main Constraints (handles all lambda functions for per-particle residual and hessian computation and computes dx)
		TSharedPtr<Softs::FGaussSeidelMainConstraints> GSMainConstraint;

		bool GetUseGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties);
		bool GetUseSOR(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties);
		bool GetDoQuasistatics(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties);
		float GetOmegaSOR(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties);
		bool GetUseGSNeohookean(const Softs::FCollectionPropertyConstFacade& Properties);
		bool GetDoBlended(const Softs::FCollectionPropertyConstFacade& Properties);
		float GetBlendedZeta(const Softs::FCollectionPropertyConstFacade& Properties);
		bool GetUseGSCorotatedCodimensionalStretch(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties);
		bool GetDoLengthBasedMuscleActivation(const Softs::FCollectionPropertyConstFacade& Properties);
		bool GetOverrideMuscleActivationWithAnimatedCurves(const Softs::FCollectionPropertyConstFacade& Properties);
		bool GetDoInverseMuscleActivation(const Softs::FCollectionPropertyConstFacade& Properties);
		bool GetClampInverseActivationToOne(const Softs::FCollectionPropertyConstFacade& Properties);
		virtual void CreatePBDRules() {};
		virtual void CreateGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties) {};
	};
} // namespace Chaos
