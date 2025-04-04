// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterPipeline.h"

void UMetaHumanCharacterPipeline::SetInstanceParameters(const FInstancedStruct& ParameterContext, const FInstancedPropertyBag& Parameters) const
{
	// Default implementation so that subclasses that don't have instance parameters don't have to implement this
	//
	// Implemented here so that we can change it in a hotfix if necessary.
}
