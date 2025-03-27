// Copyright Epic Games, Inc. All Rights Reserved.

#include "PoseSearchFeatureChannel_DistanceFromAnimNextVar.h"
#include "Component/AnimNextComponent.h"

#include "PoseSearch/PoseSearchContext.h"
#include "StructUtils/PropertyBag.h"

void UPoseSearchFeatureChannel_DistanceFromAnimNextVar::BuildQuery(UE::PoseSearch::FSearchContext& SearchContext) const
{
	using namespace UE::PoseSearch;
	const UObject* Owner = SearchContext.GetAnimContext(SampleRole);
	
	float Distance = 0.0f;

	if (const UAnimNextComponent* Component = Cast<UAnimNextComponent>(Owner))
	{
		TOptional<float> Result = Component->GetVariableFloat(DistanceVariableName);
		if (Result.IsSet())
		{
			Distance = Result.GetValue();
		}
	}
	
	FFeatureVectorHelper::EncodeFloat(SearchContext.EditFeatureVector(), ChannelDataOffset, Distance);
}
