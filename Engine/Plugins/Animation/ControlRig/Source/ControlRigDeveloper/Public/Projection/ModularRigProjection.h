// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularRigModel.h"
#include "Promises/RigPromise.h"
#include "RigVMCore/RigVMPropertyBag.h"
#include "UObject/WeakObjectPtr.h"

#include "ModularRigProjection.generated.h"

class IControlRigEditorAssetInterface;
class IControlRigRuntimeAssetInterface;
struct FPropertyBagPropertyDesc;
struct FRigVMExternalVariable;

#define UE_API CONTROLRIGDEVELOPER_API

/** One difference between two projections, addressed by key: a variable by Guid, a module by name, or the rig itself. */
struct FModularRigProjectionChange
{
	enum class ESubject : uint8
	{
		Rig,
		Variable,
		Module
	};

	enum class EKind : uint8
	{
		Added,
		Removed,
		Changed,
		Renamed
	};

	ESubject Subject = ESubject::Rig;
	EKind Kind = EKind::Changed;

	/** Set for a variable. */
	FGuid VariableGuid;

	/** Set for a module: its current name, and for a rename the name it had. */
	FName ModuleName;
	FName PreviousModuleName;
};

/** The promise that produced a constructed element, as the asset's rig last resolved it; the key carries the module instance's name. */
struct FModularRigProjectionPromise
{
	FRigPromiseKey Key;
	FName Label;

	/** How many elements the promise covers in that construction; one means the element is the promise's only one. */
	int32 NumElements = 0;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnModularRigProjectionChanged, const TArray<FModularRigProjectionChange>&);

/**
 * A transient, self-contained copy of a modular rig's authored state: the module model plus the
 * rig's variables. It is derived from the asset, which keeps the live one as a member. Today it comes from a runtime asset;
 * the same shape will be produced from Verse source, so two projections of one rig can be diffed
 * against each other and compiled back onto the asset, whichever side they came from.
 *
 * Once activated for an asset it keeps itself in step with it and reports every change by key,
 * one list per whole change: an open interaction bracket is waited out and its changes merged.
 */
USTRUCT()
struct FModularRigProjection
{
	GENERATED_BODY()

public:

	FModularRigProjection() = default;
	UE_API FModularRigProjection(const FModularRigProjection& InOther);
	UE_API FModularRigProjection& operator=(const FModularRigProjection& InOther);
	UE_API ~FModularRigProjection();

	/** InRigName defaults to the runtime asset's name, which for a Blueprint is the generated class's. */
	UE_API static FModularRigProjection Make(const IControlRigRuntimeAssetInterface* InRuntimeAsset, const FName& InRigName = NAME_None);

	/** Brings this projection in line with the asset and returns what changed, by key; empty when nothing did. */
	UE_API TArray<FModularRigProjectionChange> Sync(const IControlRigRuntimeAssetInterface* InRuntimeAsset, const FName& InRigName = NAME_None);

	/** What InTo adds, drops, renames or has differently compared to InFrom. Variables pair by Guid, modules by name. */
	UE_API static TArray<FModularRigProjectionChange> Diff(const FModularRigProjection& InFrom, const FModularRigProjection& InTo);

	/** Syncs with InAsset now and follows its notifications from here on. A second call is a no-op. */
	UE_API void Activate(IControlRigEditorAssetInterface& InAsset);
	UE_API void Deactivate();

	/** The asset's changes since the last delivery, by key, one list per whole change. */
	FOnModularRigProjectionChanged& OnChanged() { return ChangedEvent; }

	const FName& GetName() const { return Name; }
	FName& GetName() { return Name; }

	const FString& GetDescription() const { return Description; }
	FString& GetDescription() { return Description; }

	const FRigVMPropertyBag& GetVariables() const { return Variables; }
	FRigVMPropertyBag& GetVariables() { return Variables; }

	const FModularRigModel& GetModel() const { return Model; }
	FModularRigModel& GetModel() { return Model; }

	UE_API const FPropertyBagPropertyDesc* FindVariable(const FGuid& InGuid) const;
	const FRigModuleReference* FindModule(const FName& InName) const { return Model.FindModule(InName); }

	/**
	 * The promise behind each element the asset's debugged rig has constructed, from the asset's store. Resolved on
	 * call, since construction happens outside the notifications the projection follows; empty before it has.
	 */
	UE_API TMap<FRigElementKey, FModularRigProjectionPromise> ResolvePromisedElements() const;

private:

	/** The data, not the live state: a copy follows nothing. */
	void CopyDataFrom(const FModularRigProjection& InOther);

	IControlRigEditorAssetInterface* GetLiveAsset() const;

	/** Replaces the variables with InVariables and returns what that changed. */
	TArray<FModularRigProjectionChange> SyncVariables(const TArray<FRigVMExternalVariable>& InVariables);

	/** Brings one module in line with the asset: added, removed, changed, or renamed from InPreviousName. */
	TArray<FModularRigProjectionChange> SyncModule(const FName& InModuleName, const FName& InPreviousName = NAME_None);

	void HandleModularRigModified(EModularRigNotification InNotification, const FRigModuleReference* InModule);
	void HandleExternalVariablesChanged(const TArray<FRigVMExternalVariable>& InVariables);
	void HandleCompiled();

	/** Broadcasts the changes now, or holds them until the open bracket closes. */
	void ReportChanges(TArray<FModularRigProjectionChange>&& InChanges);
	void CloseBracket(bool bCanceled);

	/** Folds InNew into InOutPending so one key carries one change: a remove then an add is a change. */
	static void Merge(TArray<FModularRigProjectionChange>& InOutPending, const TArray<FModularRigProjectionChange>& InNew);

	static void FillVariables(FRigVMPropertyBag& OutVariables, const TArray<FRigVMExternalVariable>& InVariables);
	static TArray<FModularRigProjectionChange> DiffVariables(const FRigVMPropertyBag& InFrom, const FRigVMPropertyBag& InTo);
	static TArray<FModularRigProjectionChange> DiffModules(const FModularRigModel& InFrom, const FModularRigModel& InTo);

	UPROPERTY()
	FName Name = NAME_None;

	UPROPERTY()
	FString Description;

	UPROPERTY()
	FRigVMPropertyBag Variables;

	UPROPERTY()
	FModularRigModel Model;

	/** The followed asset's object; the interface is cast from it on use, and its name read fresh so a rename reaches the projection. */
	TWeakObjectPtr<UObject> LiveAssetObject;
	FDelegateHandle OnModifiedHandle;
	FDelegateHandle OnVariablesChangedHandle;
	FDelegateHandle OnVMCompiledHandle;
	FDelegateHandle OnModularRigCompiledHandle;

	int32 BracketDepth = 0;
	TArray<FModularRigProjectionChange> Pending;
	FOnModularRigProjectionChanged ChangedEvent;
};

#undef UE_API
