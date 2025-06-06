// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStatePropertyUtils.h"
#include "PropertyBindingDataView.h"
#include "SceneStateBindingCollection.h"
#include "SceneStateExecutionContext.h"

namespace UE::SceneState
{

bool ResolveProperty(const FSceneStateExecutionContext& InContext, const FSceneStatePropertyReference& InPropertyReference, FResolvePropertyResult& OutResult)
{
	const FSceneStateBindingCollection* BindingCollection = InContext.GetBindingCollection();
	if (!BindingCollection)
	{
		return false;
	}

	const FSceneStateBindingResolvedReference* ResolvedReference = BindingCollection->FindResolvedReference(InPropertyReference);
	if (!ResolvedReference || !ResolvedReference->SourceLeafProperty)
	{
		return false;
	}

	const FPropertyBindingDataView SourceDataView = InContext.FindDataView(ResolvedReference->SourceDataHandle);
	if (!SourceDataView.IsValid())
	{
		return false;
	}

	uint8* const ValuePtr = BindingCollection->ResolveProperty(*ResolvedReference, SourceDataView);
	if (!ValuePtr)
	{
		return false;
	}

	// If the Source is a Property Reference, recursively resolve property
	if (IsPropertyReference(ResolvedReference->SourceLeafProperty))
	{
		const FSceneStatePropertyReference& SourcePropertyReference = *reinterpret_cast<const FSceneStatePropertyReference*>(ValuePtr);
		return ResolveProperty(InContext, SourcePropertyReference, OutResult);
	}

	OutResult.ValuePtr = ValuePtr;
	OutResult.ResolvedReference = ResolvedReference;
	return true;
}

} // UE::SceneState
