// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularRigModel.h"
#include "RigVMFunctions/Math/RigVMMathLibrary.h"
#include "ModularRigController.generated.h"

struct FRigModuleReference;
class UModularRig;

DECLARE_MULTICAST_DELEGATE_TwoParams(FModularRigModifiedEvent, EModularRigNotification /* type */, const FRigModuleReference* /* element */);

UCLASS(BlueprintType)
class CONTROLRIG_API UModularRigController : public UObject
{
	GENERATED_UCLASS_BODY()

	UModularRigController()
		: Model(nullptr)
		, bSuspendNotifications(false)
	{
	}

	FModularRigModel* Model;
	FModularRigModifiedEvent ModifiedEvent;
	bool bSuspendNotifications;

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	FName AddModule(const FName& InModuleName, TSubclassOf<UControlRig> InClass, const FName& InParentModuleName, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool CanConnectConnectorToElement(const FRigElementKey& InConnectorKey, const FRigElementKey& InTargetKey, FText& OutErrorMessage);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool CanConnectConnectorToElements(const FRigElementKey& InConnectorKey, const TArray<FRigElementKey>& InTargetKeys, FText& OutErrorMessage);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool ConnectConnectorToElement(const FRigElementKey& InConnectorKey, const FRigElementKey& InTargetKey, bool bSetupUndo = true, bool bAutoResolveOtherConnectors = true, bool bCheckValidConnection = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool ConnectConnectorToElements(const FRigElementKey& InConnectorKey, const TArray<FRigElementKey>& InTargetKeys, bool bSetupUndo = true, bool bAutoResolveOtherConnectors = true, bool bCheckValidConnection = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool AddTargetToArrayConnector(const FRigElementKey& InConnectorKey, const FRigElementKey& InTargetKey, bool bSetupUndo = true, bool bAutoResolveOtherConnectors = true, bool bCheckValidConnection = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool DisconnectConnector(const FRigElementKey& InConnectorKey, bool bDisconnectSubModules = false, bool bSetupUndo = true);
	bool DisconnectConnector_Internal(const FRigElementKey& InConnectorKey, bool bDisconnectSubModules = false, TMap<FRigElementKey, TArray<FRigElementKey>>*OutRemovedConnections = nullptr, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	TArray<FRigElementKey> DisconnectCyclicConnectors(bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool AutoConnectSecondaryConnectors(const TArray<FRigElementKey>& InConnectorKeys, bool bReplaceExistingConnections, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool AutoConnectModules(const TArray<FName>& InModuleNames, bool bReplaceExistingConnections, bool bSetupUndo = true);

	UE_DEPRECATED(5.6, "Please rely on the overload taking an FControlRigOverrideValue")
	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool SetConfigValueInModule(const FName& InModuleName, const FName& InVariableName, const FString& InValue, bool bSetupUndo = true);
	bool SetConfigValueInModule(const FName& InModuleName, const FControlRigOverrideValue& InValue, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "Control Rig | Modules")
	bool ResetConfigValueInModule(const FName& InModuleName, const FString& InPath, bool bClearOverride = true, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool BindModuleVariable(const FName& InModuleName, const FName& InVariableName, const FString& InSourcePath, bool bSetupUndo = true);
	bool CanBindModuleVariable(const FName& InModuleName, const FName& InVariableName, const FString& InSourcePath, FText& OutErrorMessage);
	TArray<FString> GetPossibleBindings(const FName& InModuleName, const FName& InVariableName);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool UnBindModuleVariable(const FName& InModuleName, const FName& InVariableName, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool DeleteModule(const FName& InModuleName, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	FName RenameModule(const FName& InModuleName, const FName& InNewName, bool bSetupUndo = true);
	bool CanRenameModule(const FName& InModuleName, const FName& InNewName, FText& OutErrorMessage) const;

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool ReparentModule(const FName& InModuleName, const FName& InNewParentModuleName, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	FName MirrorModule(const FName& InModuleName, const FRigVMMirrorSettings& InSettings, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool SwapModuleClass(const FName& InModuleName, TSubclassOf<UControlRig> InNewClass, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool SwapModulesOfClass(TSubclassOf<UControlRig> InOldClass, TSubclassOf<UControlRig> InNewClass, bool bSetupUndo = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool SelectModule(const FName& InModuleName, const bool InSelected = true);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool DeselectModule(const FName& InModuleName);

	UFUNCTION(BlueprintCallable, Category = "ControlRig | Modules")
	bool SetModuleSelection(const TArray<FName>& InModuleNames);

	UFUNCTION(BlueprintPure, Category = "ControlRig | Modules")
	TArray<FName> GetAllModules() const;

	UFUNCTION(BlueprintPure, Category = "ControlRig | Modules")
	TArray<FName> GetSelectedModules() const;

	void RefreshModuleVariables(bool bSetupUndo = true);
	void RefreshModuleVariables(const FRigModuleReference* InModule, bool bSetupUndo = true);

	static int32 GetMaxNameLength() { return 100; }
	static void SanitizeName(FRigName& InOutName, bool bAllowNameSpaces);
	static FRigName GetSanitizedName(const FRigName& InName, bool bAllowNameSpaces);
	bool IsNameAvailable(const FRigName& InDesiredName, FString* OutErrorMessage = nullptr, const FRigModuleReference* InModuleToSkip = nullptr) const;
	FRigName GetSafeNewName(const FRigName& InDesiredName, const FRigModuleReference* InModuleToSkip = nullptr) const;
	FRigModuleReference* FindModule(const FName& InModuleName);
	const FRigModuleReference* FindModule(const FName& InModuleName) const;
	FModularRigModifiedEvent& OnModified() { return ModifiedEvent; }

	/**
	 * @param InModuleName The name of the module reference to return
	 * @return Returns the module for the given name
	 */
	UFUNCTION(BlueprintPure, Category = "ControlRig | Modules")
	FRigModuleReference GetModuleReference(FName InModuleName) const;

	/**
	 * @param InModuleName The name of the module reference to return
	 * @return Returns all of associated connectors for a given module name
	 */
	UFUNCTION(BlueprintPure, Category = "ControlRig | Modules")
	TArray<FRigElementKey> GetConnectorsForModule(FName InModuleName) const;

private:

	void SetModel(FModularRigModel* InModel) { Model = InModel; }
	void Notify(const EModularRigNotification& InNotification, const FRigModuleReference* InElement);
	UModularRig* GetDebuggedModularRig();
	const UModularRig* GetDebuggedModularRig() const;

	bool bAutomaticReparenting;

	friend struct FModularRigModel;
	friend class FModularRigControllerCompileBracketScope;
	friend class UControlRigBlueprint;
};

class CONTROLRIG_API FModularRigControllerCompileBracketScope
{
public:
   
	FModularRigControllerCompileBracketScope(UModularRigController *InController);

	~FModularRigControllerCompileBracketScope();

private:
	UModularRigController* Controller;
	bool bSuspendNotifications;
};
