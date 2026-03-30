// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayAccessor.h"

namespace PV::Facades
{
	struct PROCEDURALVEGETATION_API FGraftData
	{
		float Light;
		float UpAlignment;
		float Health;
		bool Tip;
	};
	
	class PROCEDURALVEGETATION_API FMetaInfoFacade
	{
	public:
		FMetaInfoFacade(FManagedArrayCollection& InCollection, const int32 InitialSize = 0);
		FMetaInfoFacade(const FManagedArrayCollection& InCollection);

		bool IsConst() const { return Collection == nullptr; }
		bool IsValid() const;

		void CreateGuid(const FString& InPath);
		FGuid GetGuid() const;
		
		void SetGraftAttributes(const FGraftData& InGraftData);
		FGraftData GetGraftAttributes() const;
		
		void SetLeafGrowth(const TArray<float>& InLeafGrowth);
		void SetAbscissionSenescense(const TArray<float>& InAbscissionSenescense);
		void SetLateralElongation(const TArray<float>& InLateralElongation);

		const TArray<float>& GetLeafGrowth() const;
		const TArray<float>& GetAbscissionSenescense() const;
		const TArray<float>& GetLateralElongation() const;

	protected:
		void DefineSchema(const int32 InitialSize = 0);

		const FManagedArrayCollection& ConstCollection;
		FManagedArrayCollection* Collection = nullptr;
		
		TManagedArrayAccessor<FGuid> GuidAttribute;
		TManagedArrayAccessor<TArray<float>> LeafGrowthAttribute;
		TManagedArrayAccessor<TArray<float>> AbscissionSenescenseAttribute;
		TManagedArrayAccessor<TArray<float>> LateralElongationAttribute;
		TManagedArrayAccessor<float> GraftLightAttribute;
		TManagedArrayAccessor<float> GraftUpAlignmentAttribute;
		TManagedArrayAccessor<float> GraftHealthAttribute;
		TManagedArrayAccessor<float> GraftTipAttribute;
	};
}
