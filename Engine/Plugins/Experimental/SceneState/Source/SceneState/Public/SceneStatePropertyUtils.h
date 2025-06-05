// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneStateBindingReference.h"
#include "SceneStatePropertyReferenceUtils.h"

struct FSceneStateExecutionContext;
struct FSceneStatePropertyReference;

namespace UE::SceneState
{
	/**
	 * Finds the resolved reference for the given property reference
	 * @param InContext the execution context containing the binding collection
	 * @param InPropertyReference the property reference to resolve
	 * @return the resolved reference if found, null otherwise
	 */
	SCENESTATE_API const FSceneStateBindingResolvedReference* FindResolvedReference(const FSceneStateExecutionContext& InContext, const FSceneStatePropertyReference& InPropertyReference);

	/**
	 * Resolves the given reference and execution context to the value address of the property
	 * @param InContext the execution context containing the binding collection and way to retrieve the data views
	 * @param InResolvedReference the property reference to resolve access for
	 * @return value address of the property if successful, null otherwise
	 */
	SCENESTATE_API uint8* ResolveProperty(const FSceneStateExecutionContext& InContext, const FSceneStateBindingResolvedReference& InResolvedReference);

	template<class T>
	T* ResolveProperty(const FSceneStateExecutionContext& InContext, const FSceneStatePropertyReference& InPropertyReference)
	{
		const FSceneStateBindingResolvedReference* ResolvedReference = FindResolvedReference(InContext, InPropertyReference);
		if (ResolvedReference && ResolvedReference->SourceLeafProperty && TDataTypeHelper<T>::IsValid(ResolvedReference->SourceLeafProperty))
		{
			return reinterpret_cast<T*>(ResolveProperty(InContext, *ResolvedReference));
		}
		return nullptr;
	}

} // UE::SceneState
