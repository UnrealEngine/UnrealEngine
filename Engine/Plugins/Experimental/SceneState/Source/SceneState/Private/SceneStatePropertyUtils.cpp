// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStatePropertyUtils.h"
#include "PropertyBindingDataView.h"
#include "SceneStateBindingCollection.h"
#include "SceneStateExecutionContext.h"

namespace UE::SceneState
{

const FSceneStateBindingResolvedReference* FindResolvedReference(const FSceneStateExecutionContext& InContext, const FSceneStatePropertyReference& InPropertyReference)
{
	if (const FSceneStateBindingCollection* BindingCollection = InContext.GetBindingCollection())
	{
		return BindingCollection->FindResolvedReference(InPropertyReference);
	}
	return nullptr;
}

uint8* ResolveProperty(const FSceneStateExecutionContext& InContext, const FSceneStateBindingResolvedReference& InResolvedReference)
{
	const FSceneStateBindingCollection* BindingCollection = InContext.GetBindingCollection();
	if (!BindingCollection)
	{
		return nullptr;
	}

	const FPropertyBindingDataView SourceDataView = InContext.FindDataView(InResolvedReference.SourceDataHandle);
	if (!SourceDataView.IsValid())
	{
		return nullptr;
	}

	return BindingCollection->ResolveProperty(InResolvedReference, SourceDataView);
}

} // UE::SceneState
