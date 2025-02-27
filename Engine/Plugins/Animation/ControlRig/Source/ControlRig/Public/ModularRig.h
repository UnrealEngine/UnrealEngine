// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ControlRig.h"
#include "ModularRigModel.h"
#include "ModularRig.generated.h"

struct FRigModuleInstance;

struct CONTROLRIG_API FModuleInstanceHandle
{
public:

	FModuleInstanceHandle()
		: ModularRig(nullptr)
		, ModuleName(NAME_None)
	{}

	UE_DEPRECATED(5.6, "Please use FModuleInstanceHandle(const UModularRig* InModularRig, const FName& InModuleName)")
	FModuleInstanceHandle(const UModularRig* InModularRig, const FString& InPath);
	
	FModuleInstanceHandle(const UModularRig* InModularRig, const FName& InModuleName);
	FModuleInstanceHandle(const UModularRig* InModularRig, const FRigModuleInstance* InElement);

	bool IsValid() const { return Get() != nullptr; }
	operator bool() const { return IsValid(); }
	
	const UModularRig* GetModularRig() const
	{
		if (ModularRig.IsValid())
		{
			return ModularRig.Get();
		}
		return nullptr;
	}
	const FName& GetModuleName() const { return ModuleName; }

	const FRigModuleInstance* Get() const;

private:

	mutable TSoftObjectPtr<UModularRig> ModularRig;
	FName ModuleName;
};

USTRUCT(BlueprintType)
struct CONTROLRIG_API FRigModuleInstance 
{
	GENERATED_USTRUCT_BODY()

public:
	
	FRigModuleInstance()
	: Name(NAME_None)
	, RigPtr(nullptr)
	, ParentModuleName(NAME_None)
	, CachedParentModule(nullptr)
	{
	}

	UPROPERTY()
	FName Name;

private:

	UPROPERTY(transient)
	mutable TObjectPtr<UControlRig> RigPtr;

public:
	
	UPROPERTY()
	FString ParentPath_DEPRECATED;

	UPROPERTY()
	FName ParentModuleName;

	UPROPERTY()
	TMap<FName, FRigVMExternalVariable> VariableBindings;

	FRigModuleInstance* CachedParentModule;
	TArray<FRigModuleInstance*> CachedChildren;
	mutable FCachedRigElement PrimaryConnector;

	UControlRig* GetRig() const;
	void SetRig(UControlRig* InRig);
	bool ContainsRig(const UControlRig* InRig) const;
	const FRigModuleReference* GetModuleReference() const;
	const FRigModuleInstance* GetParentModule() const;
	const FRigModuleInstance* GetRootModule() const;
	const FRigConnectorElement* FindPrimaryConnector() const;
	TArray<const FRigConnectorElement*> FindConnectors() const;
	bool IsRootModule() const;
	FString GetModulePrefix() const;
	FString GetModulePath_Deprecated() const;
	bool HasChildModule(const FName& InModuleName, bool bRecursive = true) const;
};

USTRUCT(BlueprintType)
struct CONTROLRIG_API FRigModuleExecutionElement
{
	GENERATED_USTRUCT_BODY()

	FRigModuleExecutionElement()
		: ModuleName(NAME_None)
		, ModuleInstance(nullptr)
		, EventName(NAME_None)
		, bExecuted(false)
	{}

	FRigModuleExecutionElement(FRigModuleInstance* InModule, FName InEvent)
		: ModuleName(InModule->Name)
		, ModuleInstance(InModule)
		, EventName(InEvent)
		, bExecuted(false)
	{}

	UPROPERTY()
	FName ModuleName;
	FRigModuleInstance* ModuleInstance;

	UPROPERTY()
	FName EventName;

	UPROPERTY()
	bool bExecuted;
};

/** Runs logic for mapping input data to transforms (the "Rig") */
UCLASS(Blueprintable, Abstract, editinlinenew)
class CONTROLRIG_API UModularRig : public UControlRig
{
	GENERATED_UCLASS_BODY()

	UPROPERTY()
	TArray<FRigModuleInstance> Modules;
	TArray<FRigModuleInstance*> RootModules;

	mutable TArray<FName> SupportedEvents;

public:

	virtual void PostInitProperties() override;

	// BEGIN ControlRig
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	virtual void InitializeVMs(bool bRequestInit = true) override;
	virtual bool InitializeVMs(const FName& InEventName) override;
	virtual void InitializeVMsFromCDO() override { URigVMHost::InitializeFromCDO(); }
	virtual void InitializeFromCDO() override;
	virtual void RequestInitVMs() override { URigVMHost::RequestInit(); }
	virtual bool Execute_Internal(const FName& InEventName) override;
	virtual void Evaluate_AnyThread() override;
	virtual FRigElementKeyRedirector& GetElementKeyRedirector() override { return ElementKeyRedirector; }
	virtual FRigElementKeyRedirector GetElementKeyRedirector() const override { return ElementKeyRedirector; }
	virtual bool SupportsEvent(const FName& InEventName) const override;
	virtual const TArray<FName>& GetSupportedEvents() const override;
	// END ControlRig

	UPROPERTY()
	FModularRigSettings ModularRigSettings;

	// Returns the settings of the modular rig
	const FModularRigSettings& GetModularRigSettings() const;

	UPROPERTY()
	FModularRigModel ModularRigModel;

	UPROPERTY()
	TArray<FRigModuleExecutionElement> ExecutionQueue;
	int32 ExecutionQueueFront = 0;
	void ExecuteQueue();
	void ResetExecutionQueue();

	// BEGIN UObject
	virtual void BeginDestroy() override;
	// END UObject
	
	void OnObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);

	void ResetModules(bool bDestroyModuleRigs = true);

	const FModularRigModel& GetModularRigModel() const;
	void UpdateModuleHierarchyFromCDO();
	void UpdateCachedChildren();
	void UpdateSupportedEvents() const;

	/**
	 * @return Returns all of the module paths within this rig
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig, meta=(DeprecatedFunction, DeprecationMessage="Function has been deprecated, please rely on GetModuleNames instead."))
	TArray<FString> GetModulePaths() const;

	/**
	 * @return Returns all of the module paths within this rig
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig)
	TArray<FName> GetModuleNames() const;

	const FRigModuleInstance* FindModule(const FName& InModuleName) const;
	const FRigModuleInstance* FindModule_Deprecated(const FString& InModulePath) const;
	const FRigModuleInstance* FindModule(const UControlRig* InModuleInstance) const;
	const FRigModuleInstance* FindModule(const FRigBaseElement* InElement) const;
	const FRigModuleInstance* FindModule(const FRigElementKey& InElementKey) const;

	FRigModuleInstance* FindModule(const FName& InModuleName);
	FRigModuleInstance* FindModule_Deprecated(const FString& InModulePath);
	FRigModuleInstance* FindModule(const UControlRig* InModuleInstance);
	FRigModuleInstance* FindModule(const FRigBaseElement* InElement);
	FRigModuleInstance* FindModule(const FRigElementKey& InElementKey);

	/**
	 * @param InModulePath The path of the module to retrieve the rig for
	 * @return Returns the rig instance for a given module name
	 */
	UFUNCTION(BlueprintCallable, Category=ModularRig, meta=(DeprecatedFunction, DeprecationMessage="Function has been deprecated, please rely on GetModuleRigByName instead."))
	UControlRig* GetModuleRig(FString InModulePath);
	const UControlRig* GetModuleRig_Deprecated(FString InModulePath) const;

	/**
	 * @param InModuleName The name of the module to retrieve the rig for
	 * @return Returns the rig instance for a given module name
	 */
	UFUNCTION(BlueprintCallable, Category=ModularRig)
	UControlRig* GetModuleRigByName(FName InModuleName);
	const UControlRig* GetModuleRigByName(FName InModuleName) const;

	/**
	 * @param InModulePath The path of the module to receive the parent path for
	 * @return Returns the parent path for a given module path (or an empty string)
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig, meta=(ScriptName="GetParentPath", DisplayName="Get Parent Path", DeprecatedFunction, DeprecationMessage="Function has been deprecated, please rely on GetParentModuleName instead."))
	FString GetParentPathForBP(FString InModulePath) const;

	/**
	 * @param InModuleName The name of the module to receive the parent module name for
	 * @return Returns the parent name for a given module name (or an empty string)
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig, meta=(ScriptName="GetParentModuleName", DisplayName="Get Parent Module Name"))
	FName GetParentModuleNameForBP(FName InModuleName) const;
	FName GetParentModuleName(const FName& InModuleName) const;

	void ForEachModule(TFunctionRef<bool(FRigModuleInstance*)> PerModuleFunction);
	void ForEachModule(TFunctionRef<bool(const FRigModuleInstance*)> PerModuleFunction) const;

	void ExecuteConnectorEvent(const FRigElementKey& InConnector, const FRigModuleInstance* InModuleInstance, const FRigElementKeyRedirector* InRedirector, TArray<FRigElementResolveResult>& InOutCandidates);

	/**
	 * @return Returns all of the events supported by the modules in this modular rig
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig)
	TArray<FName> GetEventsForAllModules() const;

	/**
	 * @param InModulePath The path of the module to receive the events for
	 * @return Returns the names of all supported events for a given module path
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig, meta=(DeprecatedFunction, DeprecationMessage="Function has been deprecated, please rely on GetEventsForModuleByName instead."))
	TArray<FName> GetEventsForModule(FString InModulePath) const;

	/**
	 * @param InModuleName The name of the module to receive the events for
	 * @return Returns the names of all supported events for a given module name
	 */
	UFUNCTION(BlueprintPure, Category=ModularRig)
	TArray<FName> GetEventsForModuleByName(FName InModuleName) const;

	/**
	 * @param InEvent The name of the event to run
	 * @return Returns the paths of all modules which ran the event successfully
	 */
	UFUNCTION(BlueprintCallable, Category=ModularRig)
	TArray<FName> ExecuteEventOnAllModules(FName InEvent);

	/**
	 * @param InEvent The name of the event to run
	 * @param InModulePath The name of the module to run the event on
	 * @return Returns true if the event was run successfully
	 */
	UFUNCTION(BlueprintCallable, Category=ModularRig, meta=(ScriptName="ExecuteEventOnModule", DisplayName="Execute Event On Module", DeprecatedFunction, DeprecationMessage="Function has been deprecated, please rely on ExecuteEventOnModuleByName instead."))
	bool ExecuteEventOnModuleForBP(FName InEvent, FString InModulePath);

	/**
	 * @param InEvent The name of the event to run
	 * @param InModuleName The name of the module to run the event on
	 * @return Returns true if the event was run successfully
	 */
	UFUNCTION(BlueprintCallable, Category=ModularRig, meta=(ScriptName="ExecuteEventOnModuleByName", DisplayName="Execute Event On Module By Name"))
	bool ExecuteEventOnModuleByNameForBP(FName InEvent, FName InModuleName);
	bool ExecuteEventOnModule(const FName& InEvent, FRigModuleInstance* InModule);

	/**
	 * Returns a handle to an existing module
	 * @param InModuleName The name of the module to retrieve a handle for.
	 * @return The retrieved handle (may be invalid)
	 */
	FModuleInstanceHandle GetHandle(const FName& InModuleName) const
	{
		if(FindModule(InModuleName))
		{
			return FModuleInstanceHandle((UModularRig*)this, InModuleName);
		}
		return FModuleInstanceHandle();
	}

private:

	/** Adds a module to the rig*/
	FRigModuleInstance* AddModuleInstance(const FName& InModuleName, TSubclassOf<UControlRig> InModuleClass, const FRigModuleInstance* InParent, const FRigElementKeyRedirector::FKeyMap& InConnectionMap, const TMap<FName, FString>& InVariableDefaultValues);

	/** Updates the module's variable bindings */
	bool SetModuleVariableBindings(const FName& InModuleName, const TMap<FName, FString>& InVariableBindings);

	/** Updates the module's variable values based on its binding */
	void UpdateModuleVariables(const FRigModuleInstance* InModule);

	/** Destroys / discards a module instance rig */
	static void DiscardModuleRig(UControlRig* InControlRig);

	TMap<FName, UControlRig*> PreviousModuleRigs;

	friend struct FRigModuleInstance;
};
