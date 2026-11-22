// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Dom/JsonValue.h"

class AActor;
class UActorComponent;
class UAsyncImportResult;
class UBlueprint;
class UClass;
class UInterchangeGenericAssetsPipeline;
class UObject;
struct FSubobjectDataHandle;

namespace UE::EditorToolset
{
	/**
	 * Returns whether a write to Object is allowed. Object may be an actor, or an actor component
	 * (in which case its owning actor is checked).
	 *
	 * Raises if Object (or its owning actor) sits inside a level instance that is not currently
	 * being edited.
	 */
	bool RequireEditable(UObject* Object);

	/**
	 * Updates the position, rotation, and/or scale of an actor.
	 *
	 * Raises if Actor is a blueprint actor with no root component.
	 */
	void SetActorTransform(AActor* Actor, const FTransform& Xform, bool bWorldSpace);

	/**
	 * Returns a human-readable text diff between two actors' canonical state.
	 *
	 * Raises if OldActor or NewActor is null.
	 */
	FString DiffActors(AActor* OldActor, AActor* NewActor);

	/**
	 * Adds a component of ComponentType named Name to Owner, which may be an actor instance, a
	 * Blueprint, or a SceneComponent (to attach as a child of that component).
	 *
	 * Raises if Owner is null, ComponentType is not an ActorComponent subclass, or the underlying
	 * subobject creation fails.
	 *
	 * If UndoDescription is not empty, the edit is recorded as one undo transaction with that title,
	 * opened once the arguments check out. Otherwise it records none of its own, so a caller can
	 * wrap it in a transaction.
	 */
	UActorComponent* AddComponent(
		UObject* Owner, UClass* ComponentType, const FString& Name, const FText& UndoDescription = FText::GetEmpty());

	/**
	 * Adds a new component subobject as a child of BaseHandle, renames it to Name, and returns the
	 * new component.
	 *
	 * Raises and returns nullptr if the SubobjectDataSubsystem reports a failure (e.g. Blueprint
	 * has no SimpleConstructionScript).
	 */
	UActorComponent* AddComponentSubobject(
		const FSubobjectDataHandle& BaseHandle, UClass* ComponentType, const FString& Name, UBlueprint* Blueprint);

	/**
	 * Imports a mesh file through Interchange with the pipelines an editor import of it uses (the
	 * project's default pipeline stack for its format), so the import differs from an editor
	 * import only in the options applied here.
	 *
	 * Configure adjusts the stack's generic assets pipeline, where the mesh and animation options
	 * live, after bImportMaterials and bImportTextures are applied to it. When that pipeline places
	 * assets in subfolders, FolderPath/AssetName is not checked for conflicts, leaving them to
	 * Interchange as an editor import does.
	 *
	 * The result holds an error if SourceFile is not a mesh format Interchange imports, or if the
	 * stack has no generic assets pipeline to apply the options to.
	 */
	UAsyncImportResult* ImportMeshFile(
		const FString& FolderPath, const FString& AssetName, const FString& SourceFile,
		bool bImportMaterials, bool bImportTextures, bool bReplaceExisting, bool bSave, UClass* MeshClass,
		TFunctionRef<void(UInterchangeGenericAssetsPipeline& Pipeline)> Configure);
}
