// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectChooser_UAFGraph.h"

#include "ChooserPlayerTraitData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ObjectChooser_UAFGraph)

UObject* FUAFGraphChooser::ChooseObject(FChooserEvaluationContext& Context) const
{
	if (Context.Params.Num() >= 2)
	{
		if (FUAFChooserPlayerSettings* Settings = Context.Params[1].GetPtr<FUAFChooserPlayerSettings>())
		{
			Settings->FactoryParams = const_cast<FAnimNextFactoryParams*>(&Parameters);
		}
	}
	return Asset;
}

FObjectChooserBase::EIteratorStatus FUAFGraphChooser::IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const
{
	return Callback.Execute(Asset);
}
