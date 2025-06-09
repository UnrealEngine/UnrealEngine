// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ControlRigBlueprintGeneratedClass.h"
#include "UObject/ObjectMacros.h"
#include "Engine/Blueprint.h"
#include "Engine/Texture2D.h"
#include "ControlRigDefines.h"
#include "Rigs/RigHierarchyContainer.h"
#include "Rigs/RigHierarchy.h"
#include "Interfaces/Interface_PreviewMeshProvider.h"
#include "ControlRigGizmoLibrary.h"
#include "ControlRigSchema.h"
#include "RigVMCore/RigVMStatistics.h"
#include "RigVMModel/RigVMClient.h"
#include "ControlRigValidationPass.h"
#include "RigVMBlueprint.h"
#include "Rigs/RigModuleDefines.h"
#include "ModularRigModel.h"

#if WITH_EDITOR
#include "Kismet2/CompilerResultsLog.h"
#include "Overrides/SOverrideListWidget.h"
#endif

#include "ControlRigBlueprint.generated.h"

class URigVMBlueprintGeneratedClass;
class USkeletalMesh;
class UControlRigGraph;
struct FEndLoadPackageContext;

UENUM(BlueprintType)
enum class EControlRigType : uint8
{
	IndependentRig = 0,
	RigModule = 1,
	ModularRig = 2,
	MAX // Invalid
};

USTRUCT(BlueprintType)
struct FModuleReferenceData
{
	GENERATED_BODY()

public:
	
	FModuleReferenceData(){}

	FModuleReferenceData(const FRigModuleReference* InModule)
	{
		if (InModule)
		{
			ModulePath = InModule->GetModulePath();
			if (InModule->Class.IsValid())
			{
				ReferencedModule = InModule->Class.Get();
			}
		}
	}

	UPROPERTY()
	FString ModulePath;

	UPROPERTY()
	FSoftClassPath ReferencedModule;
};

UCLASS(MinimalAPI, BlueprintType, meta=(IgnoreClassThumbnail))
class UControlRigBlueprint : public URigVMBlueprint, public IInterface_PreviewMeshProvider, public IRigHierarchyProvider
{
	GENERATED_UCLASS_BODY()

public:
	CONTROLRIGDEVELOPER_API UControlRigBlueprint();

	//  --- IRigVMClientHost interface ---
	virtual UClass* GetRigVMSchemaClass() const override { return UControlRigSchema::StaticClass(); }
	virtual UScriptStruct* GetRigVMExecuteContextStruct() const override { return FControlRigExecuteContext::StaticStruct(); }
	CONTROLRIGDEVELOPER_API virtual UClass* GetRigVMEdGraphClass() const override;
	CONTROLRIGDEVELOPER_API virtual UClass* GetRigVMEdGraphNodeClass() const override;
	CONTROLRIGDEVELOPER_API virtual UClass* GetRigVMEdGraphSchemaClass() const override;
	CONTROLRIGDEVELOPER_API virtual UClass* GetRigVMEditorSettingsClass() const override;

	// URigVMBlueprint interface
	virtual UClass* GetRigVMBlueprintGeneratedClassPrototype() const override { return UControlRigBlueprintGeneratedClass::StaticClass(); }
	CONTROLRIGDEVELOPER_API virtual TArray<FString> GeneratePythonCommands(const FString InNewBlueprintName) override;
	CONTROLRIGDEVELOPER_API virtual void GetPreloadDependencies(TArray<UObject*>& OutDeps) override;
#if WITH_EDITOR
	CONTROLRIGDEVELOPER_API virtual const FLazyName& GetPanelPinFactoryName() const override;
	static inline const FLazyName ControlRigPanelNodeFactoryName = FLazyName(TEXT("FControlRigGraphPanelPinFactory"));
	CONTROLRIGDEVELOPER_API virtual IRigVMEditorModule* GetEditorModule() const override;
#endif

	CONTROLRIGDEVELOPER_API virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR

	// UBlueprint interface
	CONTROLRIGDEVELOPER_API virtual UClass* GetBlueprintClass() const override;
	CONTROLRIGDEVELOPER_API virtual UClass* RegenerateClass(UClass* ClassToRegenerate, UObject* PreviousCDO) override;
	virtual bool SupportedByDefaultBlueprintFactory() const override { return false; }
	virtual bool IsValidForBytecodeOnlyRecompile() const override { return false; }
	CONTROLRIGDEVELOPER_API virtual void GetTypeActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const override;
	CONTROLRIGDEVELOPER_API virtual void GetInstanceActions(FBlueprintActionDatabaseRegistrar& ActionRegistrar) const override;
	CONTROLRIGDEVELOPER_API virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
	CONTROLRIGDEVELOPER_API virtual void PostLoad() override;
	CONTROLRIGDEVELOPER_API virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
	CONTROLRIGDEVELOPER_API virtual void PostDuplicate(bool bDuplicateForPIE) override;
	CONTROLRIGDEVELOPER_API virtual void PostRename(UObject* OldOuter, const FName OldName) override;
	CONTROLRIGDEVELOPER_API virtual bool RequiresForceLoadMembers(UObject* InObject) const override;

	virtual bool SupportsGlobalVariables() const override { return true; }
	virtual bool SupportsLocalVariables() const override { return !IsModularRig(); }
	virtual bool SupportsFunctions() const override { return !IsModularRig(); }
	virtual bool SupportsEventGraphs() const override { return !IsModularRig(); }


	// UObject interface
	CONTROLRIGDEVELOPER_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	CONTROLRIGDEVELOPER_API virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent) override;

#endif	// #if WITH_EDITOR

	UFUNCTION(BlueprintCallable, Category = "VM")
	CONTROLRIGDEVELOPER_API UClass* GetControlRigClass() const;

	CONTROLRIGDEVELOPER_API bool IsModularRig() const;

	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	UControlRig* CreateControlRig() { return Cast<UControlRig>(CreateRigVMHost()); }

	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	UControlRig* GetDebuggedControlRig() { return Cast<UControlRig>(GetDebuggedRigVMHost()); } 

	/** IInterface_PreviewMeshProvider interface */
	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API virtual void SetPreviewMesh(USkeletalMesh* PreviewMesh, bool bMarkAsDirty = true) override;
	
	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API virtual USkeletalMesh* GetPreviewMesh() const override;

	UFUNCTION(BlueprintPure, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API bool IsControlRigModule() const;

#if WITH_EDITORONLY_DATA
	
	bool CanTurnIntoControlRigModule_Blueprint(bool InAutoConvertHierarchy = false) const { return CanTurnIntoControlRigModule(InAutoConvertHierarchy); }

	CONTROLRIGDEVELOPER_API bool CanTurnIntoControlRigModule(bool InAutoConvertHierarchy, FString* OutErrorMessage = nullptr) const;

	UFUNCTION(BlueprintCallable, meta = (DisplayName = "TurnIntoControlRigModule", ScriptName = "TurnIntoControlRigModule"), Category = "Control Rig Blueprint")
	bool TurnIntoControlRigModule_Blueprint() { return TurnIntoControlRigModule(); }

	CONTROLRIGDEVELOPER_API bool TurnIntoControlRigModule(bool InAutoConvertHierarchy = false, FString* OutErrorMessage = nullptr);

	UFUNCTION(BlueprintPure, meta = (DisplayName = "CanTurnIntoStandaloneRig", ScriptName = "CanTurnIntoStandaloneRig"), Category = "Control Rig Blueprint")
	bool CanTurnIntoStandaloneRig_Blueprint() const { return CanTurnIntoStandaloneRig(); }

	CONTROLRIGDEVELOPER_API bool CanTurnIntoStandaloneRig(FString* OutErrorMessage = nullptr) const;

	UFUNCTION(BlueprintCallable, meta = (DisplayName = "TurnIntoStandaloneRig", ScriptName = "TurnIntoStandaloneRig"), Category = "Control Rig Blueprint")
	bool TurnIntoStandaloneRig_Blueprint() { return TurnIntoStandaloneRig(); }

	CONTROLRIGDEVELOPER_API bool TurnIntoStandaloneRig(FString* OutErrorMessage = nullptr);

	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API TArray<URigVMNode*> ConvertHierarchyElementsToSpawnerNodes(URigHierarchy* InHierarchy, TArray<FRigElementKey> InKeys, bool bRemoveElements = true);

#endif // WITH_EDITORONLY_DATA

	UFUNCTION(BlueprintPure, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API UTexture2D* GetRigModuleIcon() const;

	DECLARE_EVENT_OneParam(UControlRigBlueprint, FOnRigTypeChanged, UControlRigBlueprint*);

	FOnRigTypeChanged& OnRigTypeChanged() { return OnRigTypeChangedDelegate; }

	/// IRigHierarchyProvider interface
	virtual URigHierarchy* GetHierarchy() const override
	{
		return Hierarchy;
	}

	UPROPERTY(EditAnywhere, Category = "Modular Rig")
	FModularRigSettings ModularRigSettings;

	UPROPERTY(EditAnywhere, Category = "Hierarchy")
	FRigHierarchySettings HierarchySettings;

	UPROPERTY(EditAnywhere, Category = "Hierarchy", AssetRegistrySearchable)
	FRigModuleSettings RigModuleSettings;

	// This relates to FAssetThumbnailPool::CustomThumbnailTagName and allows
	// the thumbnail pool to show the thumbnail of the icon rather than the
	// rig itself to avoid deploying the 3D renderer.
	UPROPERTY(EditAnywhere, Category = "Hierarchy", AssetRegistrySearchable)
	FString CustomThumbnail;

	/** Asset searchable information module references in this rig */
	UPROPERTY(AssetRegistrySearchable)
	TArray<FModuleReferenceData> ModuleReferenceData;

	UPROPERTY()
	TMap<FRigElementKey, FRigElementKey> ConnectionMap_DEPRECATED;

	UPROPERTY()
	TMap<FRigElementKey, FRigElementKeyCollection> ArrayConnectionMap;

	UFUNCTION(BlueprintPure, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API TArray<FModuleReferenceData> FindReferencesToModule() const;

	static CONTROLRIGDEVELOPER_API EControlRigType GetRigType(const FAssetData& InAsset);
	static CONTROLRIGDEVELOPER_API TArray<FSoftObjectPath> GetReferencesToRigModule(const FAssetData& InModuleAsset);

	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API void UpdateExposedModuleConnectors() const;

#if WITH_EDITOR
	CONTROLRIGDEVELOPER_API TArray<FOverrideStatusSubject> GetOverrideSubjects() const;
	CONTROLRIGDEVELOPER_API uint32 GetOverrideSubjectsHash() const;
#endif
	
protected:

	CONTROLRIGDEVELOPER_API TArray<FModuleReferenceData> GetModuleReferenceData() const;

	FOnRigTypeChanged OnRigTypeChangedDelegate;
	
	CONTROLRIGDEVELOPER_API bool ResolveConnector(const FRigElementKey& DraggedKey, const FRigElementKey& TargetKey, bool bSetupUndoRedo = true);
	CONTROLRIGDEVELOPER_API bool ResolveConnectorToArray(const FRigElementKey& DraggedKey, const TArray<FRigElementKey>& TargetKeys, bool bSetupUndoRedo = true);

	CONTROLRIGDEVELOPER_API void UpdateConnectionMapFromModel();

	/** Asset searchable information about exposed public functions on this rig */
	UPROPERTY(AssetRegistrySearchable)
	TArray<FRigVMOldPublicFunctionData> PublicFunctions_DEPRECATED;

	CONTROLRIGDEVELOPER_API virtual void SetupDefaultObjectDuringCompilation(URigVMHost* InCDO) override;

public:

	CONTROLRIGDEVELOPER_API virtual void SetupPinRedirectorsForBackwardsCompatibility() override;

	UFUNCTION(BlueprintCallable, Category = "VM")
	static CONTROLRIGDEVELOPER_API TArray<UControlRigBlueprint*> GetCurrentlyOpenRigBlueprints();

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	TSoftObjectPtr<UControlRigShapeLibrary> GizmoLibrary_DEPRECATED;

	UPROPERTY(EditAnywhere, Category = Shapes)
	TArray<TSoftObjectPtr<UControlRigShapeLibrary>> ShapeLibraries;

	CONTROLRIGDEVELOPER_API const FControlRigShapeDefinition* GetControlShapeByName(const FName& InName) const;

	UPROPERTY(transient, DuplicateTransient, meta = (DisplayName = "VM Statistics", DisplayAfter = "VMCompileSettings"))
	FRigVMStatistics Statistics_DEPRECATED;
#endif

	UPROPERTY(EditAnywhere, Category = "Drawing")
	FRigVMDrawContainer DrawContainer;

#if WITH_EDITOR
	/** Remove a transient / temporary control used to interact with a pin */
	CONTROLRIGDEVELOPER_API FName AddTransientControl(const URigVMUnitNode* InNode, const FRigDirectManipulationTarget& InTarget);

	/** Remove a transient / temporary control used to interact with a pin */
	CONTROLRIGDEVELOPER_API FName RemoveTransientControl(const URigVMUnitNode* InNode, const FRigDirectManipulationTarget& InTarget);

	/** Remove a transient / temporary control used to interact with a bone */
	CONTROLRIGDEVELOPER_API FName AddTransientControl(const FRigElementKey& InElement);

	/** Remove a transient / temporary control used to interact with a bone */
	CONTROLRIGDEVELOPER_API FName RemoveTransientControl(const FRigElementKey& InElement);

	/** Removes all  transient / temporary control used to interact with pins */
	CONTROLRIGDEVELOPER_API void ClearTransientControls();

#endif

	UPROPERTY(EditAnywhere, Category = "Influence Map")
	FRigInfluenceMapPerEvent Influences;

public:

#if WITH_EDITORONLY_DATA
	UPROPERTY()
	FRigHierarchyContainer HierarchyContainer_DEPRECATED;
#endif

	UPROPERTY(BlueprintReadOnly, Category = "Hierarchy")
	TObjectPtr<URigHierarchy> Hierarchy;

	UFUNCTION(BlueprintCallable, Category = "Hierarchy")
	URigHierarchyController* GetHierarchyController() { return Hierarchy->GetController(true); }

	UPROPERTY(BlueprintReadOnly, Category = "Modules")
	FModularRigModel ModularRigModel;

	UFUNCTION(BlueprintCallable, Category = "Modules")
	CONTROLRIGDEVELOPER_API UModularRigController* GetModularRigController();

	UFUNCTION(BlueprintCallable, Category = "Control Rig Blueprint")
	CONTROLRIGDEVELOPER_API void RecompileModularRig();

	UPROPERTY(AssetRegistrySearchable)
	EControlRigType ControlRigType;

	UPROPERTY(AssetRegistrySearchable)
	FName ItemTypeDisplayName = TEXT("Control Rig");

private:

	/** Whether or not this rig has an Inversion Event */
	UPROPERTY(AssetRegistrySearchable)
	bool bSupportsInversion;

	/** Whether or not this rig has Controls on It */
	UPROPERTY(AssetRegistrySearchable)
	bool bSupportsControls;

	/** The default skeletal mesh to use when previewing this asset */
#if WITH_EDITORONLY_DATA
	UPROPERTY(AssetRegistrySearchable, EditAnywhere, Category="Control Rig Blueprint")
	TSoftObjectPtr<USkeletalMesh> PreviewSkeletalMesh;
#endif

	/** The skeleton from import into a hierarchy */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable, EditAnywhere, Category="Control Rig Blueprint")
	TSoftObjectPtr<UObject> SourceHierarchyImport;

	/** The skeleton from import into a curve */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable, EditAnywhere, Category="Control Rig Blueprint")
	TSoftObjectPtr<UObject> SourceCurveImport;

	/** If set to true, this control rig has animatable controls */
	UPROPERTY(AssetRegistrySearchable)
	bool bExposesAnimatableControls;
public:

	/** If set to true, multiple control rig tracks can be created for the same rig in sequencer*/
	UPROPERTY(EditAnywhere, Category="Sequencer", AssetRegistrySearchable)
	bool bAllowMultipleInstances = false;

private:

	static CONTROLRIGDEVELOPER_API TArray<UControlRigBlueprint*> sCurrentlyOpenedRigBlueprints;

	CONTROLRIGDEVELOPER_API virtual void PathDomainSpecificContentOnLoad() override;
	CONTROLRIGDEVELOPER_API virtual void GetBackwardsCompatibilityPublicFunctions(TArray<FName>& BackwardsCompatiblePublicFunctions, TMap<URigVMLibraryNode*, FRigVMGraphFunctionHeader>& OldHeaders) override;
	CONTROLRIGDEVELOPER_API void PatchRigElementKeyCacheOnLoad();
	CONTROLRIGDEVELOPER_API void PatchPropagateToChildren();

protected:
	CONTROLRIGDEVELOPER_API virtual void CreateMemberVariablesOnLoad() override;
	CONTROLRIGDEVELOPER_API virtual void PatchVariableNodesOnLoad() override;

public:
	CONTROLRIGDEVELOPER_API void UpdateElementKeyRedirector(UControlRig* InControlRig) const;
	CONTROLRIGDEVELOPER_API void PropagatePoseFromInstanceToBP(UControlRig* InControlRig) const;
	CONTROLRIGDEVELOPER_API void PropagatePoseFromBPToInstances() const;
	CONTROLRIGDEVELOPER_API void PropagateHierarchyFromBPToInstances() const;
	CONTROLRIGDEVELOPER_API void PropagateDrawInstructionsFromBPToInstances() const;
	CONTROLRIGDEVELOPER_API void PropagatePropertyFromBPToInstances(FRigElementKey InRigElement, const FProperty* InProperty) const;
	CONTROLRIGDEVELOPER_API void PropagatePropertyFromInstanceToBP(FRigElementKey InRigElement, const FProperty* InProperty, UControlRig* InInstance) const;
	CONTROLRIGDEVELOPER_API void PropagateModuleHierarchyFromBPToInstances() const;
	CONTROLRIGDEVELOPER_API void UpdateModularDependencyDelegates();
	CONTROLRIGDEVELOPER_API void OnModularDependencyVMCompiled(UObject* InBlueprint, URigVM* InVM, FRigVMExtendedExecuteContext& InExecuteContext);
	CONTROLRIGDEVELOPER_API void OnModularDependencyChanged(URigVMBlueprint* InBlueprint);
	CONTROLRIGDEVELOPER_API void RequestConstructionOnAllModules();
	CONTROLRIGDEVELOPER_API void RefreshModuleVariables();
	CONTROLRIGDEVELOPER_API void RefreshModuleVariables(const FRigModuleReference* InModule);
	CONTROLRIGDEVELOPER_API void RefreshModuleConnectors();
	CONTROLRIGDEVELOPER_API void RefreshModuleConnectors(const FRigModuleReference* InModule, bool bPropagateHierarchy = true);

	/**
	* Returns the modified event, which can be used to 
	* subscribe to topological changes happening within the hierarchy. The event is broadcast only after all hierarchy instances are up to date
	* @return The event used for subscription.
	*/
	FRigHierarchyModifiedEvent& OnHierarchyModified() { return HierarchyModifiedEvent; }

	FOnRigVMRefreshEditorEvent& OnModularRigPreCompiled() { return ModularRigPreCompiled; }
	FOnRigVMRefreshEditorEvent& OnModularRigCompiled() { return ModularRigCompiled; }

private:

	UPROPERTY()
	TObjectPtr<UControlRigValidator> Validator;

	FRigHierarchyModifiedEvent	HierarchyModifiedEvent;
	FOnRigVMRefreshEditorEvent ModularRigPreCompiled;
	FOnRigVMRefreshEditorEvent ModularRigCompiled;

	UPROPERTY(transient, DuplicateTransient)
	int32 ModulesRecompilationBracket = 0;


	CONTROLRIGDEVELOPER_API void HandleHierarchyModified(ERigHierarchyNotification InNotification, URigHierarchy* InHierarchy, const FRigNotificationSubject& InSubject);
	CONTROLRIGDEVELOPER_API void HandleHierarchyElementKeyChanged(const FRigElementKey& InOldKey, const FRigElementKey& InNewKey);
	CONTROLRIGDEVELOPER_API void HandleHierarchyComponentKeyChanged(const FRigComponentKey& InOldKey, const FRigComponentKey& InNewKey);

	CONTROLRIGDEVELOPER_API void HandleRigModulesModified(EModularRigNotification InNotification, const FRigModuleReference* InModule);

#if WITH_EDITOR
	CONTROLRIGDEVELOPER_API virtual void HandlePackageDone() override;
	CONTROLRIGDEVELOPER_API virtual void HandleConfigureRigVMController(const FRigVMClient* InClient, URigVMController* InControllerToConfigure) override;
#endif

	CONTROLRIGDEVELOPER_API void UpdateConnectionMapAfterRename(const FString& InOldModuleName);

	// Class used to temporarily cache all 
	// current control values and reapply them
	// on destruction
	class FControlValueScope
	{
	public: 
		CONTROLRIGDEVELOPER_API FControlValueScope(UControlRigBlueprint* InBlueprint);
		CONTROLRIGDEVELOPER_API ~FControlValueScope();

	private:

		UControlRigBlueprint* Blueprint;
		TMap<FName, FRigControlValue> ControlValues;
	};

	UPROPERTY()
	float DebugBoneRadius;

#if WITH_EDITOR
		
public:

	/** Shape libraries to load during package load completed */ 
	TArray<FString> ShapeLibrariesToLoadOnPackageLoaded;

#endif

private:

	friend class FControlRigBlueprintCompilerContext;
	friend class SRigHierarchy;
	friend class SRigCurveContainer;
	friend class FControlRigBaseEditor;
#if WITH_RIGVMLEGACYEDITOR
	friend class FControlRigLegacyEditor;
#endif
	friend class FControlRigEditor;
	friend class UEngineTestControlRig;
	friend class FControlRigEditMode;
	friend class FControlRigBlueprintActions;
	friend class FControlRigDrawContainerDetails;
	friend class UDefaultControlRigManipulationLayer;
	friend struct FRigValidationTabSummoner;
	friend class UAnimGraphNode_ControlRig;
	friend class UControlRigThumbnailRenderer;
	friend class FControlRigGraphDetails;
	friend class FControlRigEditorModule;
	friend class UControlRigComponent;
	friend struct FControlRigGraphSchemaAction_PromoteToVariable;
	friend class UControlRigGraphSchema;
	friend class FControlRigBlueprintDetails;
	friend class FRigConnectorElementDetails;
};
