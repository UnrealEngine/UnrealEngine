// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PropertyBindingBindingCollection.h"
#include "SceneStateBinding.h"
#include "SceneStateBindingDesc.h"
#include "SceneStateBindingReference.h"
#include "SceneStateBindingCollection.generated.h"

struct FSceneStatePropertyReference;

namespace UE::SceneState::Editor
{
	class FBindingCompiler;
}

/** Holds all the property bindings to use in execution */
USTRUCT()
struct FSceneStateBindingCollection : public FPropertyBindingBindingCollection
{
	GENERATED_BODY()

	TArrayView<FSceneStateBindingDesc> GetMutableBindingDescs()
	{
		return BindingDescs;
	}

	TArrayView<FSceneStateBinding> GetMutableBindings()
	{
		return Bindings;
	}

	/** Finds the binding desc matching the given data handle */
	SCENESTATEBINDING_API const FSceneStateBindingDesc* FindBindingDesc(FSceneStateBindingDataHandle InDataHandle) const;

	/** Retrieves the resolved reference for the given property reference */
	SCENESTATEBINDING_API const FSceneStateBindingResolvedReference* FindResolvedReference(const FSceneStatePropertyReference& InPropertyReference) const;

	/**
	 * Resolves the property access for the given reference and data view
	 * @note This does not deal with recursive resolution (for cases where the reference is to another reference).
	 * Prefer using UE::SceneState::ResolveProperty instead.
	 */
	SCENESTATEBINDING_API uint8* ResolveProperty(const FSceneStateBindingResolvedReference& InResolvedReference, FPropertyBindingDataView InDataView) const;

	//~ Begin FPropertyBindingBindingCollection
#if WITH_EDITOR
	SCENESTATEBINDING_API virtual FPropertyBindingBinding* AddBindingInternal(const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath) override;
	SCENESTATEBINDING_API virtual void RemoveBindingsInternal(TFunctionRef<bool(FPropertyBindingBinding&)> InPredicate) override;
	SCENESTATEBINDING_API virtual bool HasBindingInternal(TFunctionRef<bool(const FPropertyBindingBinding&)> InPredicate) const override;
	SCENESTATEBINDING_API virtual const FPropertyBindingBinding* FindBindingInternal(TFunctionRef<bool(const FPropertyBindingBinding&)> InPredicate) const override;
#endif
	SCENESTATEBINDING_API virtual int32 GetNumBindings() const override;
	SCENESTATEBINDING_API virtual int32 GetNumBindableStructDescriptors() const override;
	SCENESTATEBINDING_API virtual const FPropertyBindingBindableStructDescriptor* GetBindableStructDescriptorFromHandle(FConstStructView InSourceHandleView) const override;
	SCENESTATEBINDING_API virtual void ForEachBinding(TFunctionRef<void(const FPropertyBindingBinding& Binding)> InFunction) const override;
	SCENESTATEBINDING_API virtual void ForEachBinding(FPropertyBindingIndex16 InBegin, FPropertyBindingIndex16 InEnd, TFunctionRef<void(const FPropertyBindingBinding& Binding, const int32 BindingIndex)> InFunction) const override;
	SCENESTATEBINDING_API virtual void ForEachMutableBinding(TFunctionRef<void(FPropertyBindingBinding& Binding)> InFunction) override;
	SCENESTATEBINDING_API virtual void VisitBindings(TFunctionRef<EVisitResult(const FPropertyBindingBinding& Binding)> InFunction) const override;
	SCENESTATEBINDING_API virtual void VisitMutableBindings(TFunctionRef<EVisitResult(FPropertyBindingBinding& Binding)> InFunction) override;
	SCENESTATEBINDING_API virtual void OnReset() override;
	SCENESTATEBINDING_API virtual void VisitSourceStructDescriptorInternal(TFunctionRef<EVisitResult(const FPropertyBindingBindableStructDescriptor&)> InFunction) const override;
	[[nodiscard]] SCENESTATEBINDING_API virtual bool OnResolvingPaths() override;
	//~ End FPropertyBindingBindingCollection

private:
	UPROPERTY()
	TArray<FSceneStateBindingDesc> BindingDescs;

	/** Contains all the bindings from a source data to a target data */
	UPROPERTY()
	TArray<FSceneStateBinding> Bindings;

	/**
	 * Contains all the reference bindings from a source data.
	 * This gets set and populated during scene state compilation.
	 */
	UPROPERTY()
	TArray<FSceneStateBindingReference> References;

	/** Contains the references that have been resolved for use at runtime */
	UPROPERTY()
	TArray<FSceneStateBindingResolvedReference> ResolvedReferences;

	friend UE::SceneState::Editor::FBindingCompiler;
};
