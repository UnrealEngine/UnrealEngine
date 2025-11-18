// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigVMHost.h"
#include "RigVMCore/RigVM.h"
#include "RigVMCore/RigVMGraphFunctionHost.h"
#include "RigVMCore/RigVMMemoryStorageStruct.h"
#include "RigVMCore/RigVMVariableDescription.h"

#include "RigVMRuntimeAsset.generated.h"

#define UE_API RIGVM_API

DECLARE_MULTICAST_DELEGATE_OneParam(FOnRigVMPreVariablesChanged,  const FName);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnRigVMPostVariablesChanged, const FName);


/**
 * Enumerates states a RigVMAsset can be in.
 * Copied from EBlueprintStatus.
 */
UENUM()
enum ERigVMAssetStatus : int
{
	/** Asset is in an unknown state. */
	RVMA_Unknown,
	/** Asset has been modified but not recompiled. */
	RVMA_Dirty,
	/** Asset tried but failed to be compiled. */
	RVMA_Error,
	/** Asset has been compiled since it was last modified. */
	RVMA_UpToDate,
	/** Asset is in the process of being created for the first time. */
	RVMA_BeingCreated,
	/** Asset has been compiled since it was last modified. There are warnings. */
	RVMA_UpToDateWithWarnings,
	RVMA_MAX,
};

UINTERFACE(MinimalAPI, BlueprintType)
class URigVMRuntimeAssetInterface : public UInterface
{
	GENERATED_BODY()
};

class IRigVMRuntimeAssetInterface
{
	GENERATED_BODY()

protected:
	mutable TArray<TObjectPtr<UObject>> ArchetypeInstances;


public:

#if WITH_EDITORONLY_DATA
	virtual TObjectPtr<UObject> GetEditorOnlyData() = 0;
	virtual const TObjectPtr<UObject> GetEditorOnlyData() const = 0;
#endif // WITH_EDITORONLY_DATA

	virtual UClass* GetRigVMHostClass() const = 0;
	virtual URigVM* GetVM() = 0;

	virtual TArray<FRigVMExternalVariable> GetExternalVariables() = 0;
	virtual TArray<FRigVMGraphVariableDescription> GetAssetVariables() = 0;
	virtual FProperty* FindGeneratedPropertyByName(const FName& InName) = 0;
	virtual const FProperty* FindGeneratedPropertyByName(const FName& InName) const { return const_cast<IRigVMRuntimeAssetInterface*>(this)->FindGeneratedPropertyByName(InName); }
	virtual FRigVMGraphVariableDescription FindAssetVariable(const FName& InName) const = 0;
#if WITH_EDITOR
	virtual FOnRigVMPreVariablesChanged& OnPreVariablesChanged() = 0;
	virtual FOnRigVMPostVariablesChanged& OnPostVariablesChanged() = 0;
	virtual FName AddHostMemberVariableFromExternal(FRigVMExternalVariable InVariableToCreate, FString InDefaultValue = FString()) = 0;
	virtual bool RemoveMemberVariable(const FName& InName) = 0;
	virtual bool BulkRemoveMemberVariables(const TArray<FName>& InNames) = 0;
	virtual bool RenameMemberVariable(const FName& InOldName, const FName& InNewName) = 0;
	virtual bool ChangeMemberVariableType(const FName& InName, const FString& InCPPType, bool bIsPublic, bool bIsReadOnly, FString InDefaultValue) = 0;
	virtual FText GetVariableTooltip(const FName& InName) const = 0;
	virtual bool SetVariableTooltip(const FName& InName, const FText& InTooltip) = 0;
	virtual FString GetVariableCategory(const FName& InName) const = 0;
	virtual bool SetVariableCategory(const FName& InName, const FString& InCategory) = 0;
	virtual bool SetVariableMetadataValue(const FName& InName, const FName& InKey, const FString& InValue) = 0;
	virtual bool RemoveVariableMetadataValue(const FName& InName, const FName& InKey) = 0;
	virtual FString GetVariableMetadataValue(const FName& InName, const FName& InKey) const = 0;
	virtual bool SetVariableExposeOnSpawn(const FName& InName, const bool bInExposeOnSpawn) = 0;
	virtual bool SetVariableExposeToCinematics(const FName& InName, const bool bInExposeToCinematics) = 0;
	virtual bool SetVariablePrivate(const FName& InName, const bool bInPrivate) = 0;
	virtual bool SetVariablePublic(const FName& InName, const bool bIsPublic) = 0;
	virtual FString GetVariableDefaultValue(const FName& InName) const { return FindAssetVariable(InName).DefaultValue; }
#endif
	
	virtual FRigVMRuntimeSettings& GetVMRuntimeSettings() = 0;
	virtual FRigVMVariant& GetAssetVariant() = 0;
	virtual const FRigVMVariant& GetAssetVariant() const { return const_cast<IRigVMRuntimeAssetInterface*>(this)->GetAssetVariant(); }
	virtual TArray<FRigVMGraphFunctionHeader>& GetPublicGraphFunctions() = 0;
	virtual TMap<FString, FSoftObjectPath>& GetUserDefinedStructGuidToPathName() = 0;
	virtual TMap<FString, FSoftObjectPath>& GetUserDefinedEnumToPathName() = 0;
	virtual TSet<TObjectPtr<UObject>>& GetUserDefinedTypesInUse() = 0;
	virtual TArray<FName> GetSupportedEventNames() = 0;
	virtual void UpdateSupportedEventNames() = 0;
	virtual TArray<UObject*> GetArchetypeInstances(bool bIncludeDerivedClass) const = 0;
	virtual ERigVMAssetStatus GetAssetStatus() const = 0;
	virtual void SetAssetStatus(const ERigVMAssetStatus& InStatus) = 0;
	virtual bool IsUpToDate() const = 0;
	virtual FRigVMExtendedExecuteContext* GetRigVMExtendedExecuteContext() = 0;
	virtual void MarkAssetAsModified(FPropertyChangedEvent PropertyChangedEvent) = 0;
	virtual void MarkAssetAsStructurallyModified(bool bSkipDirtyAssetStatus) = 0;
	virtual URigVMHost* InstantiateObject(UObject* InOuter) = 0;
	virtual bool InitializeInstance(URigVMHost* InInstance) = 0;
	virtual const TArray<FString>& GetRequiredPlugins(bool bRefresh = true) const = 0;
	virtual FRigVMPropertyBag* GetVariablesPropertyBag() = 0;

	friend class IRigVMEditorAssetInterface;

};

UCLASS(MinimalAPI, Abstract)
class URigVMRuntimeAsset : public UObject, public IRigVMRuntimeAssetInterface, public IRigVMGraphFunctionHost
{
	GENERATED_BODY()

protected:

	virtual FRigVMGraphFunctionStore* GetRigVMGraphFunctionStore() override { return &GraphFunctionStore; }
	virtual const FRigVMGraphFunctionStore* GetRigVMGraphFunctionStore() const override { return &GraphFunctionStore; }

	UE_API virtual void PostLoad() override;
	UE_API virtual void PreDuplicate(FObjectDuplicationParameters& DupParams) override;
	UE_API virtual void PostDuplicate(bool bDuplicateForPIE) override;

	virtual UClass* GetRigVMHostClass() const override { return URigVMHost::StaticClass(); }
	virtual URigVM* GetVM() override { return VM; }

	// Variables Begin
	UE_API virtual TArray<FRigVMExternalVariable> GetExternalVariables() override;
	UE_API virtual TArray<FRigVMGraphVariableDescription> GetAssetVariables() override;
	UE_API virtual FProperty* FindGeneratedPropertyByName(const FName& InName) override;
	UE_API virtual FRigVMGraphVariableDescription FindAssetVariable(const FName& InName) const override;
#if WITH_EDITOR
	FOnRigVMPreVariablesChanged OnPreVariablesChangedDelegate;
	FOnRigVMPostVariablesChanged OnPostVariablesChangedDelegate;
	virtual FOnRigVMPreVariablesChanged& OnPreVariablesChanged() override { return OnPreVariablesChangedDelegate; }
	virtual FOnRigVMPreVariablesChanged& OnPostVariablesChanged() override { return OnPostVariablesChangedDelegate; }
	bool bIsModifyingVariables = false;
	UE_API virtual bool RemoveMemberVariable(const FName& InName) override;
	UE_API virtual bool BulkRemoveMemberVariables(const TArray<FName>& InNames) override;
	UE_API virtual bool RenameMemberVariable(const FName& InOldName, const FName& InNewName) override;
	UE_API virtual bool ChangeMemberVariableType(const FName& InName, const FString& InCPPType, bool bIsPublic, bool bIsReadOnly, FString InDefaultValue) override;
	UE_API virtual FText GetVariableTooltip(const FName& InName) const override;
	UE_API virtual bool SetVariableTooltip(const FName& InName, const FText& InTooltip) override;
	UE_API virtual FString GetVariableCategory(const FName& InName) const override;
	UE_API virtual bool SetVariableCategory(const FName& InName, const FString& InCategory) override;
	UE_API virtual FString GetVariableMetadataValue(const FName& InName, const FName& InKey) const override;
	UE_API virtual bool SetVariableMetadataValue(const FName& InName, const FName& InKey, const FString& InValue) override;
	UE_API virtual bool RemoveVariableMetadataValue(const FName& InName, const FName& InKey) override;
	UE_API virtual bool SetVariableExposeOnSpawn(const FName& InName, const bool bInExposeOnSpawn) override;
	UE_API virtual bool SetVariableExposeToCinematics(const FName& InName, const bool bInExposeToCinematics) override;
	UE_API virtual bool SetVariablePrivate(const FName& InName, const bool bInPrivate) override;
	UE_API virtual bool SetVariablePublic(const FName& InName, const bool bIsPublic) override;
	UE_API virtual FName AddHostMemberVariableFromExternal(FRigVMExternalVariable InVariableToCreate, FString InDefaultValue = FString()) override;
#endif
	// Variables End

	virtual FRigVMRuntimeSettings& GetVMRuntimeSettings() override { return RuntimeSettings; }
	virtual FRigVMVariant& GetAssetVariant() override { return Variant; }
	virtual TArray<FRigVMGraphFunctionHeader>& GetPublicGraphFunctions() override { return PublicGraphFunctions; }
	virtual TMap<FString, FSoftObjectPath>& GetUserDefinedStructGuidToPathName() override { return UserDefinedStructGuidToPathName; }
	virtual TMap<FString, FSoftObjectPath>& GetUserDefinedEnumToPathName() override { return UserDefinedEnumToPathName; }
	virtual TSet<TObjectPtr<UObject>>& GetUserDefinedTypesInUse() override { return UserDefinedTypesInUse; }
	virtual TArray<FName> GetSupportedEventNames() override { return SupportedEventNames; }
	UE_API virtual void UpdateSupportedEventNames() override;
	UE_API virtual TArray<UObject*> GetArchetypeInstances(bool bIncludeDerivedClass) const override;
	virtual ERigVMAssetStatus GetAssetStatus() const override { return Status; }
	virtual void SetAssetStatus(const ERigVMAssetStatus& InStatus) override { Status = InStatus; }
	UE_API virtual bool IsUpToDate() const override;
	virtual FRigVMExtendedExecuteContext* GetRigVMExtendedExecuteContext() override { return &ExecuteContext; }
	UE_API virtual void MarkAssetAsModified(FPropertyChangedEvent PropertyChangedEvent = FPropertyChangedEvent(nullptr)) override;
	UE_API virtual void MarkAssetAsStructurallyModified(bool bSkipDirtyAssetStatus) override;
	UE_API virtual const TArray<FString>& GetRequiredPlugins(bool bRefresh = true) const override;
	UE_API virtual void GenerateRequiredPluginsData(FRigVMExtendedExecuteContext& InContext);
	virtual FRigVMPropertyBag* GetVariablesPropertyBag() override { return &Variables; }

public:
	UE_API virtual void Initialize(UClass* InEditorOnlyDataClass);
	UE_API URigVMHost* InstantiateObject(UObject* InOuter);
	UE_API virtual bool InitializeInstance(URigVMHost* InInstance) override;

#if WITH_EDITORONLY_DATA
	virtual TObjectPtr<UObject> GetEditorOnlyData() override { return EditorAsset;}
	virtual const TObjectPtr<UObject> GetEditorOnlyData() const override { return EditorAsset;}
#endif

protected:

	UPROPERTY()
	TObjectPtr<URigVM> VM;

	UPROPERTY()
	FRigVMExtendedExecuteContext ExecuteContext;

	UPROPERTY()
	FRigVMPropertyBag Variables;

	UPROPERTY()
	FRigVMGraphFunctionStore GraphFunctionStore;

	/** Asset searchable information about exposed public functions on this rig */
	UPROPERTY(AssetRegistrySearchable)
	TArray<FRigVMGraphFunctionHeader> PublicGraphFunctions;

	UPROPERTY(EditAnywhere, Category = "VM")
	FRigVMRuntimeSettings RuntimeSettings;

	UPROPERTY()
	FRigVMDrawContainer DrawContainer;

	/** Variant information about this asset */
	UPROPERTY(EditAnywhere, AssetRegistrySearchable, Category = "Variant")
	FRigVMVariant Variant;

	UPROPERTY()
	TMap<FString, FSoftObjectPath> UserDefinedStructGuidToPathName;
	UPROPERTY()
	TMap<FString, FSoftObjectPath> UserDefinedEnumToPathName;
	UPROPERTY(transient)
	TSet<TObjectPtr<UObject>> UserDefinedTypesInUse;

	/** The event names this rigvm blueprint contains */
	UPROPERTY(AssetRegistrySearchable)
	TArray<FName> SupportedEventNames;

	/** The current status of this blueprint */
	UPROPERTY(transient)
	TEnumAsByte<ERigVMAssetStatus> Status;

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TObjectPtr<UObject> EditorAsset; // The outer of this object is the runtime asset

#endif

	UPROPERTY(VisibleAnywhere, AssetRegistrySearchable, Category = "Dependencies")
	TArray<FString> RequiredPlugins;

	/** Array of user data stored with the asset */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Instanced, Category = "Default")
	TArray<TObjectPtr<UAssetUserData>> AssetUserData;

#if WITH_EDITORONLY_DATA
	/** Array of user data stored with the asset */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Instanced, Category = "Default")
	TArray<TObjectPtr<UAssetUserData>> AssetUserDataEditorOnly;
#endif


	friend class FRigVMExampleAssetActions;
	friend class FRigVMAssetVariablesChangeScope;
};

#if WITH_EDITOR
class FRigVMAssetVariablesChangeScope
{
public:
   
	UE_API FRigVMAssetVariablesChangeScope(URigVMRuntimeAsset* InAsset, const FName InVariableName);

	UE_API ~FRigVMAssetVariablesChangeScope();

private:

	const FName VariableName;
	URigVMRuntimeAsset* Asset;
};
#endif

#undef UE_API