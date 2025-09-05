// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/BlueprintGeneratedClass.h"
#include "StructUtils/SharedStruct.h"
#include "SceneStateGeneratedClass.generated.h"

#define UE_API SCENESTATE_API

class UUserDefinedStruct;
struct FSceneStateTemplateData;

namespace UE::SceneState::Editor
{
	class FBindingCompiler;
	class FBindingFunctionCompiler;
	class FBlueprintCompilerContext;
	class FStateMachineCompiler;
}

/**
 * Object Class for the Scene State Object
 * Holds the template data for scene state objects.
 * @see FSceneStateTemplateData
 * @see FSceneStateExecutionContext
 */
UCLASS(MinimalAPI)
class USceneStateGeneratedClass : public UBlueprintGeneratedClass
{
	GENERATED_BODY()

public:
	UE_API USceneStateGeneratedClass();

	UE_API FConstSharedStruct GetSharedTemplateData() const;

	//~ Begin UClass
	UE_API virtual void Link(FArchive& Ar, bool bInRelinkExistingProperties) override;
	UE_API virtual void PurgeClass(bool bInRecompilingOnLoad) override;
	//~ End UClass

	//~ Begin UObject
	UE_API virtual void PostLoad() override;
	UE_API virtual void BeginDestroy() override;
	//~ End UObject

private:
	FSceneStateTemplateData& GetTemplateData();

	/** Called to resolve the template data bindings */
	UE_API void ResolveBindings();

	bool IsFullClass() const;

#if WITH_EDITOR
	void OnObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementMap);
	void OnStructsReinstanced(const UUserDefinedStruct& InStruct);
#endif

	/** Scene State template data (FSceneStateTemplateData) for this class. */
	UPROPERTY()
	FSharedStruct SharedTemplateData;

#if WITH_EDITOR
	FDelegateHandle OnObjectsReinstancedHandle;
	FDelegateHandle OnStructsReinstancedHandle;
#endif

	friend UE::SceneState::Editor::FBindingCompiler;
	friend UE::SceneState::Editor::FBindingFunctionCompiler;
	friend UE::SceneState::Editor::FBlueprintCompilerContext;
	friend UE::SceneState::Editor::FStateMachineCompiler;
	friend class USceneStateBlueprint;
};

#undef UE_API
