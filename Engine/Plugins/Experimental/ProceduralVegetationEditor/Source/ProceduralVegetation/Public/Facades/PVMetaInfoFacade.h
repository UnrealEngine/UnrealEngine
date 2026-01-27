// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayAccessor.h"

namespace PV::Facades
{
	class PROCEDURALVEGETATION_API FMetaInfoFacade
	{
	public:
		FMetaInfoFacade(FManagedArrayCollection& InCollection, const int32 InitialSize = 0);
		FMetaInfoFacade(const FManagedArrayCollection& InCollection);

		bool IsConst() const { return Collection == nullptr; }
		bool IsValid() const;

		void CreateGuid(const FString& InPath);
		FGuid GetGuid() const;
		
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
	};
}
