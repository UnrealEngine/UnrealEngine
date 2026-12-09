// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "SubobjectDataAdapterBase.h"

struct FInstancedStruct;

class FEntitySubobjectDataSubsystemAdapter : public FSubobjectDataSubsystemAdapterBase
{
	using Super = FSubobjectDataSubsystemAdapterBase;
public:
	virtual bool CanIntercept_GatherSubobjectData(const UE::Editor::FSubobjectEditorContext& Context) const override;
	virtual void GatherSubobjectData(
		const UE::Editor::FSubobjectEditorContext& Context,
		TArray<FSubobjectDataHandle>& OutArray,
		TFunctionRef<FSubobjectDataHandle()> CreateSubobjectData) const override;

	virtual bool CanIntercept_FindSceneRootForSubobject(const FSubobjectDataHandle& InHandle) const override;
	virtual FSubobjectDataHandle FindSceneRootForSubobject(const FSubobjectDataHandle& InHandle) const override;
	
	virtual bool CanIntercept_DeleteSubobjects(
		const FSubobjectDataHandle& ContextHandle,
		const TArray<FSubobjectDataHandle>& SubobjectsToDelete,
		UBlueprint* BPContext = nullptr,
		bool bForce = false) const override;
	virtual int32 DeleteSubobjects(
		const FSubobjectDataHandle& ContextHandle,
		const TArray<FSubobjectDataHandle>& SubobjectsToDelete) const override;
	
	virtual bool CanIntercept_CanCopySubobjects(
		const TArray<FSubobjectDataHandle>& Handles) const override;
	virtual bool CanCopySubobjects(
		const TArray<FSubobjectDataHandle>& Handles) const override;
	
	virtual bool CanIntercept_CopySubobjects(
		const TArray<FSubobjectDataHandle>& Handles,
		UBlueprint* BpContext) const override;
	virtual void CopySubobjects(
		const TArray<FSubobjectDataHandle>& Handles,
		UBlueprint* BpContext) const override;

	virtual bool CanIntercept_CanPasteSubobjects(
		const FSubobjectDataHandle& RootHandle,
		UBlueprint* BPContext) const override;
	virtual bool CanPasteSubobjects(
		const FSubobjectDataHandle& RootHandle,
		UBlueprint* Blueprint) const override;

	virtual bool CanIntercept_PasteSubobjects(
		const FSubobjectDataHandle& RootHandle,
		const TArray<FSubobjectDataHandle>& NewParentHandles,
		UBlueprint* BPContext) const override;
	virtual void PasteSubobjects(
		const FSubobjectDataHandle& RootHandle,
		const TArray<FSubobjectDataHandle>& NewParentHandles,
		UBlueprint* Blueprint,
		TArray<FSubobjectDataHandle>& OutPastedHandles) const override;
	
	virtual bool CanIntercept_CanDuplicateSubobjects(
		const FSubobjectDataHandle& Context,
		const TArray<FSubobjectDataHandle>& SubobjectsToDup) const override;
	virtual bool CanDuplicateSubobjects(
		const FSubobjectDataHandle& Context,
		const TArray<FSubobjectDataHandle>& SubobjectsToDup) const override;
	
	virtual bool CanIntercept_DuplicateSubobjects(
		const FSubobjectDataHandle& Context,
		const TArray<FSubobjectDataHandle>& SubobjectsToDup,
		UBlueprint* BpContext) const override;
	virtual void DuplicateSubobjects(
		const FSubobjectDataHandle& Context,
		const TArray<FSubobjectDataHandle>& SubobjectsToDup,
		UBlueprint* BpContext,
		TArray<FSubobjectDataHandle>& OutNewSubobjects) const override;
};

class FEntitySubobjectDataAdapter : public FSubobjectDataAdapterBase
{
	using Super = FSubobjectDataAdapterBase;
public:	
	virtual FString GetDisplayString(const FSubobjectData& Data, bool bShowNativeComponentNames) const override;
	virtual bool IsComponent(const FSubobjectData& Data) const override;
	virtual bool IsRootActor(const FSubobjectData& Data) const override;
	virtual bool CanEdit(const FSubobjectData& Data) const override;
	virtual bool CanDelete(const FSubobjectData& Data) const override;
	virtual bool CanDuplicate(const FSubobjectData& Data) const override;
	virtual bool CanCopy(const FSubobjectData& Data) const override;
	virtual bool CanReparent(const FSubobjectData& Data) const override;
	virtual bool CanRename(const FSubobjectData& Data) const override;
	virtual const UObject* GetObject(const FSubobjectData& Data, bool bEventIfPendingKill = false) const override;
	virtual const UObject* GetObjectForBlueprint(const FSubobjectData& Data, UBlueprint* Blueprint) const override;
	virtual const UActorComponent* GetComponentTemplate(const FSubobjectData& Data, bool bEvenIfPendingKill = false) const override;
	virtual const UActorComponent* FindComponentInstanceInActor(const FSubobjectData& Data, const AActor* InActor) const override;
	virtual UActorComponent* FindMutableComponentInstanceInActor(const FSubobjectData& Data, const AActor* InActor) const override;
	virtual UBlueprint* GetBlueprint(const FSubobjectData& Data) const override;
	virtual UBlueprint* GetBlueprintBeingEdited(const FSubobjectData& Data) const override;
	virtual bool IsInstancedComponent(const FSubobjectData& Data) const override;
	virtual bool IsInstancedActor(const FSubobjectData& Data) const override;
	virtual bool IsNativeComponent(const FSubobjectData& Data) const override;
	virtual bool IsBlueprintInheritedComponent(const FSubobjectData& Data) const override;
	virtual bool IsInheritedComponent(const FSubobjectData& Data) const override;
	virtual bool IsSceneComponent(const FSubobjectData& Data) const override;
	virtual bool IsRootComponent(const FSubobjectData& Data) const override;
	virtual bool IsDefaultSceneRoot(const FSubobjectData& Data) const override;
	virtual bool SceneRootHasDefaultName(const FSubobjectData& Data) const override;
	virtual bool IsChildActor(const FSubobjectData& Data) const override;
	virtual bool IsChildActorSubtreeObject(const FSubobjectData& Data) const override;
	virtual bool IsActor(const FSubobjectData& Data) const override;
	virtual bool IsInstancedInheritedComponent(const FSubobjectData& Data) const override;
	virtual bool IsAttachedTo(const FSubobjectData& Data, const FSubobjectDataHandle& InHandle) const override;
	virtual FText GetDragDropDisplayText(const FSubobjectData& Data) const override;
	virtual FText GetDisplayNameContextModifiers(const FSubobjectData& Data, bool bShowNativeComponentNames = true) const override;
	virtual FText GetSecondaryDisplayText(const FSubobjectData& Data) const override;
	virtual FText GetDisplayName(const FSubobjectData& Data) const override;
	virtual FName GetVariableName(const FSubobjectData& Data) const override;
	virtual FText GetSocketName(const FSubobjectData& Data) const override;
	virtual FName GetSocketFName(const FSubobjectData& Data) const override;
	virtual bool HasValidSocket(const FSubobjectData& Data) const override;
	virtual void SetSocketName(FSubobjectData& Data, FName InNewName) const override;
	virtual void SetupAttachment(FSubobjectData& Data, FName SocketName, const FSubobjectDataHandle& AttachParentHandle) const override;
	virtual FSubobjectDataHandle FindChildByObject(const FSubobjectData& Data, UObject* ContextObject) const override;
	virtual FText GetAssetName(const FSubobjectData& Data) const override;
	virtual FText GetAssetPath(const FSubobjectData& Data) const override;
	virtual bool IsAssetVisible(const FSubobjectData& Data) const override;
	virtual FText GetToolTipText(const FSubobjectData& Data) const override;
	virtual FText GetMobilityToolTipText(const FSubobjectData& Data) const override;
	virtual FText GetComponentEditorOnlyTooltipText(const FSubobjectData& Data) const override;
	virtual FText GetIntroducedInToolTipText(const FSubobjectData& Data) const override;
	virtual FText GetComponentAddSourceToolTipText(const FSubobjectData& Data) const override;
	virtual bool ShouldShowMobilityInTooltip(const FSubobjectData& Data) const override;
	virtual bool ShouldShowEditorOnlyInTooltip(const FSubobjectData& Data) const override;
	virtual FText GetActorDisplayText(const FSubobjectData& Data) const override;
};
