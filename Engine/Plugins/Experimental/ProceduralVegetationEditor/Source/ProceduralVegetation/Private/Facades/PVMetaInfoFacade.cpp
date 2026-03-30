// Copyright Epic Games, Inc. All Rights Reserved.

#include "Facades/PVMetaInfoFacade.h"
#include "Facades/PVAttributesNames.h"

namespace PV::Facades
{
	FMetaInfoFacade::FMetaInfoFacade(FManagedArrayCollection& InCollection, const int32 InitialSize)
		: ConstCollection(InCollection)
		, Collection(&InCollection)
		, GuidAttribute(InCollection, AttributeNames::Guid, GroupNames::DetailsGroup)
		, LeafGrowthAttribute(InCollection, AttributeNames::LeafGrowth, GroupNames::DetailsGroup)
		, AbscissionSenescenseAttribute(InCollection, AttributeNames::AbscissionSenescense, GroupNames::DetailsGroup)
		, LateralElongationAttribute(InCollection, AttributeNames::LateralElongation, GroupNames::DetailsGroup)
		, GraftLightAttribute(InCollection, AttributeNames::GraftLight, GroupNames::DetailsGroup)
		, GraftUpAlignmentAttribute(InCollection, AttributeNames::GraftUpAlignment, GroupNames::DetailsGroup)
		, GraftHealthAttribute(InCollection, AttributeNames::GraftHealth, GroupNames::DetailsGroup)
		, GraftTipAttribute(InCollection, AttributeNames::GraftTip, GroupNames::DetailsGroup)
	{
		DefineSchema(InitialSize);
	}

	FMetaInfoFacade::FMetaInfoFacade(const FManagedArrayCollection& InCollection)
		: ConstCollection(InCollection)
		, Collection(nullptr)
		, GuidAttribute(InCollection, AttributeNames::Guid, GroupNames::DetailsGroup)
		, LeafGrowthAttribute(InCollection, AttributeNames::LeafGrowth, GroupNames::DetailsGroup)
		, AbscissionSenescenseAttribute(InCollection, AttributeNames::AbscissionSenescense, GroupNames::DetailsGroup)
		, LateralElongationAttribute(InCollection, AttributeNames::LateralElongation, GroupNames::DetailsGroup)
		, GraftLightAttribute(InCollection, AttributeNames::GraftLight, GroupNames::DetailsGroup)
		, GraftUpAlignmentAttribute(InCollection, AttributeNames::GraftUpAlignment, GroupNames::DetailsGroup)
		, GraftHealthAttribute(InCollection, AttributeNames::GraftHealth, GroupNames::DetailsGroup)
		, GraftTipAttribute(InCollection, AttributeNames::GraftTip, GroupNames::DetailsGroup)
	{}

	void FMetaInfoFacade::DefineSchema(const int32 InitialSize)
	{
		check(!IsConst());

		if (!Collection->HasGroup(GroupNames::DetailsGroup))
		{
			Collection->AddGroup(GroupNames::DetailsGroup);
		}

		GuidAttribute.Add();
		GraftLightAttribute.Add();
		GraftUpAlignmentAttribute.Add();
		GraftHealthAttribute.Add();
		GraftTipAttribute.Add();
		LeafGrowthAttribute.Add();
		AbscissionSenescenseAttribute.Add();
		LateralElongationAttribute.Add();
	}

	bool FMetaInfoFacade::IsValid() const
	{
		return GuidAttribute.IsValid();
	}

	void FMetaInfoFacade::CreateGuid(const FString& InPath)
	{
		check(!IsConst());

		int32 NumElements = Collection->NumElements(GroupNames::DetailsGroup);

		if(NumElements == 0)
		{
			Collection->AddElements(1, GroupNames::DetailsGroup);
		}
		
		GuidAttribute.Modify()[0] = FGuid::NewDeterministicGuid(InPath);
	}

	FGuid FMetaInfoFacade::GetGuid() const
	{
		if(GuidAttribute.IsValid() && GuidAttribute.IsValidIndex(0))
		{
			return GuidAttribute[0];
		}

		return FGuid::NewGuid();
	}

	void FMetaInfoFacade::SetGraftAttributes(const FGraftData& InGraftData)
	{
		check(!IsConst());

		int32 NumElements = Collection->NumElements(GroupNames::DetailsGroup);

		if(NumElements == 0)
		{
			Collection->AddElements(1, GroupNames::DetailsGroup);
		}
		
		GraftLightAttribute.Modify()[0] = InGraftData.Light;
		GraftUpAlignmentAttribute.Modify()[0] = InGraftData.UpAlignment;
		GraftHealthAttribute.Modify()[0] = InGraftData.Health;
		GraftTipAttribute.Modify()[0] = InGraftData.Tip ? 1 : 0;
	}

	FGraftData FMetaInfoFacade::GetGraftAttributes() const
	{
		FGraftData GraftData = {};
		
		if (GraftLightAttribute.IsValidIndex(0))
			GraftData.Light = GraftLightAttribute[0];
		
		if (GraftUpAlignmentAttribute.IsValidIndex(0))
			GraftData.UpAlignment = GraftUpAlignmentAttribute[0];
		
		if (GraftHealthAttribute.IsValidIndex(0))
			GraftData.Health = GraftHealthAttribute[0];
			
		if (GraftTipAttribute.IsValidIndex(0))
			GraftData.Tip = (GraftTipAttribute[0] > 0);
		
		return GraftData;
	}

	void FMetaInfoFacade::SetLeafGrowth(const TArray<float>& InLeafGrowth)
	{
		check(!IsConst());
		if (Collection->NumElements(GroupNames::DetailsGroup) == 0)
		{
			Collection->AddElements(1, GroupNames::DetailsGroup);
		}
		LeafGrowthAttribute.Modify()[0] = InLeafGrowth;
	}

	void FMetaInfoFacade::SetAbscissionSenescense(const TArray<float>& InAbscissionSenescense)
	{
		check(!IsConst());
		if (Collection->NumElements(GroupNames::DetailsGroup) == 0)
		{
			Collection->AddElements(1, GroupNames::DetailsGroup);
		}
		AbscissionSenescenseAttribute.Modify()[0] = InAbscissionSenescense;
	}

	void FMetaInfoFacade::SetLateralElongation(const TArray<float>& InLateralElongation)
	{
		check(!IsConst());
		if (Collection->NumElements(GroupNames::DetailsGroup) == 0)
		{
			Collection->AddElements(1, GroupNames::DetailsGroup);
		}
		LateralElongationAttribute.Modify()[0] = InLateralElongation;
	}

	const TArray<float>& FMetaInfoFacade::GetLeafGrowth() const
	{
		if(LeafGrowthAttribute.IsValid() && LeafGrowthAttribute.IsValidIndex(0))
		{
			return LeafGrowthAttribute[0];
		}

		static TArray<float> DefaultLeafGrowthArray;
		return DefaultLeafGrowthArray;
	}

	const TArray<float>& FMetaInfoFacade::GetAbscissionSenescense() const
	{
		if(AbscissionSenescenseAttribute.IsValid() && AbscissionSenescenseAttribute.IsValidIndex(0))
		{
			return AbscissionSenescenseAttribute[0];
		}

		static TArray<float> DefaultAbscissionSenescenseArray;
		return DefaultAbscissionSenescenseArray;
	}
	
	const TArray<float>& FMetaInfoFacade::GetLateralElongation() const
	{
		if(LateralElongationAttribute.IsValid() && LateralElongationAttribute.IsValidIndex(0))
		{
			return LateralElongationAttribute[0];
		}

		static TArray<float> DefaultLateralElongationArray;
		return DefaultLateralElongationArray;
	}
}
