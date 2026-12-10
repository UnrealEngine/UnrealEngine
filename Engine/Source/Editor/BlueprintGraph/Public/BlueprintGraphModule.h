// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "KismetCompilerModule.h"
#include "Templates/SubclassOf.h"
#include "UObject/TopLevelAssetPath.h"

class FBlueprintActionFilter;
struct FBlueprintActionInfo;
struct FAssetBlueprintGraphActions;
class UBlueprint;
class UBlueprintGeneratedClass;

class FBlueprintGraphModule : public IKismetCompilerInterface
{
public:
	DECLARE_DELEGATE_RetVal_TwoParams(bool, FActionMenuRejectionTest, FBlueprintActionFilter const&, FBlueprintActionInfo&);
	/**
	 * Provides access to a list of additional rejection tests that will be  
	 * utilized when constructing Blueprint context/action menus. Helpful to 
	 * game modules, so they can inject their own custom filtering (and hide 
	 * options that may be undesired for their specific project).
	 *
	 * These rejection tests will be ran after all the standard filter tests, 
	 * and in the order that they are in this array.
	 * 
	 * @return An array of additional rejection tests for FBlueprintActionFilter.
	 */
	TArray<FActionMenuRejectionTest>& GetExtendedActionMenuFilters() { return ExtendedMenuFilters; }

	virtual void ShutdownModule() override;
	BLUEPRINTGRAPH_API void RegisterGraphAction(const UClass* AssetType, TUniquePtr<FAssetBlueprintGraphActions> Action);
	BLUEPRINTGRAPH_API void UnregisterGraphAction(const UClass* AssetType);
	const FAssetBlueprintGraphActions* GetAssetBlueprintGraphActions(const UClass* AssetType) const;

	// Implementation of the IKismetCompilerInterface
	virtual void RefreshVariables(UBlueprint* Blueprint) override final;
	virtual void CompileStructure(class UUserDefinedStruct* Struct, FCompilerResultsLog& Results) override;
	virtual void RecoverCorruptedBlueprint(class UBlueprint* Blueprint) override;
	virtual void RemoveBlueprintGeneratedClasses(class UBlueprint* Blueprint) override;
	virtual TArray<IBlueprintCompiler*>& GetCompilers() override { return Compilers; }
	virtual void OverrideBPTypeForClass(UClass* Class, TSubclassOf<UBlueprint> BlueprintType) override;
	virtual void OverrideBPTypeForClassInEditor(UClass* Class, TSubclassOf<UBlueprint> BlueprintType) override;
	virtual void OverrideBPGCTypeForBPType(TSubclassOf<UBlueprint> BlueprintType, TSubclassOf<UBlueprintGeneratedClass> BPGCType) override;
	virtual void ValidateBPAndClassType(UBlueprint* BP, FCompilerResultsLog& OutResults) override;
	virtual void GetBlueprintTypesForClass(UClass* ParentClass, UClass*& OutBlueprintClass, UClass*& OutBlueprintGeneratedClass) const override;
	virtual void GetSubclassesWithDifferingBlueprintTypes(UClass* Class, TSet<const UClass*>& OutMismatchedSubclasses) const override;
	// End implementation

	static TSubclassOf<UBlueprint> FindBlueprintType(UClass* ForClass, const TMap<FTopLevelAssetPath, TSubclassOf<UBlueprint>>& FromMap);

private:
	/** Customizations for specific assets that want to customize their interactions with the Blueprint Graph window */
	TMap<const UClass*, TUniquePtr< FAssetBlueprintGraphActions>> AssetBlueprintGraphActions;

	TArray<FActionMenuRejectionTest> ExtendedMenuFilters;

	// these are all pointers to native reflection data, so don't require gc visibility
	// this will frustrate hotreload, though - hot reload of objects used as keys or values
	// doesn't really work anyway:
	TMap<FTopLevelAssetPath, TSubclassOf<UBlueprint>> ClassToBPType;
	TMap<FTopLevelAssetPath, TSubclassOf<UBlueprint>> ClassToEditorBPType;
	TMap<TSubclassOf<UBlueprint>, TSubclassOf<UBlueprintGeneratedClass>> BPTypeToBPGCType;

	TArray<IBlueprintCompiler*> Compilers;
};
