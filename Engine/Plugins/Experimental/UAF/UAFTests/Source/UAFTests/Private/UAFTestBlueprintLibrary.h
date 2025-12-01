// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AutomationTestModule.h"
#include "UAFCompilationScope.h"
#include "Factories/Factory.h"
#include "Module/AnimNextModule_EditorData.h"
#include "UObject/Class.h"
#include "UAFTestBlueprintLibrary.generated.h"

UCLASS()
class UUAFTestBlueprintLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
	
public:
		
	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static void RecompileVM(UAnimNextRigVMAsset* InAsset) 
	{	
		if (InAsset)
		{
			UE::UAF::UncookedOnly::Compilation::RequestAssetCompilation(InAsset);
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::RecompileVM"))
		}
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMGraph* GetModel(UAnimNextRigVMAsset* InAsset, const UEdGraph* InEdGraph = nullptr) 
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetModel(); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetModel"))
		}
		
		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMGraph* GetDefaultModel(UAnimNextRigVMAsset* InAsset)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetDefaultModel(); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetDefaultModel"))
		}
		
		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static TArray<URigVMGraph*> GetAllModels(UAnimNextRigVMAsset* InAsset)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetAllModels(); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetAllModels"))
		}

		return TArray<URigVMGraph*>();
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMFunctionLibrary* GetLocalFunctionLibrary(UAnimNextRigVMAsset* InAsset)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetLocalFunctionLibrary(); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetLocalFunctionLibrary"))
		}

		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMFunctionLibrary* GetOrCreateLocalFunctionLibrary(UAnimNextRigVMAsset* InAsset, bool bSetupUndoRedo = true)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetOrCreateLocalFunctionLibrary(bSetupUndoRedo); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetOrCreateLocalFunctionLibrary"))
		}

		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMGraph* AddModel(UAnimNextRigVMAsset* InAsset, FString InName = TEXT("Rig Graph"), bool bSetupUndoRedo = true, bool bPrintPythonCommand = true)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->AddModel(InName, bSetupUndoRedo, bPrintPythonCommand); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::AddModel"))
		}

		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static bool RemoveModel(UAnimNextRigVMAsset* InAsset, FString InName = TEXT("Rig Graph"), bool bSetupUndoRedo = true, bool bPrintPythonCommand = true)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->RemoveModel(InName, bSetupUndoRedo, bPrintPythonCommand); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::RemoveModel"))
		}

		return false;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMController* GetController(UAnimNextRigVMAsset* InAsset, const URigVMGraph* InGraph = nullptr)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetController(InGraph); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetController"))
		}

		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMController* GetControllerByName(UAnimNextRigVMAsset* InAsset, const FString InGraphName = TEXT(""))
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetControllerByName(InGraphName); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetControllerByName"))
		}

		return nullptr;
	}

	UFUNCTION(BlueprintCallable, Category = "UAF|Test", meta=(ScriptMethod))
	static URigVMController* GetOrCreateController(UAnimNextRigVMAsset* InAsset, URigVMGraph* InGraph = nullptr)
	{
		if (InAsset)
		{
			return UE::UAF::UncookedOnly::FUtils::GetEditorData(InAsset)->GetController(InGraph); 
		}
		else
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::GetOrCreateController"))
		}

		return nullptr;
	}
	
	UFUNCTION(BlueprintCallable, Category="UAFTest", meta=(ScriptMethod))
	static void ExecuteVM(UAnimNextModule* InModule, const FName& InEventName, bool& bExecutionResult, TArray<FString>& OutMessages)
	{
		bExecutionResult = false;
		
		if (InModule == nullptr)
		{
			UE_LOG(LogAnimation, Warning, TEXT("Invalid Asset in UUAFTestBlueprintLibrary::ExecuteVM"))
			return;
		}
	
		if (!InModule->SupportsEvent(InEventName))
		{
			UE_LOG(LogAnimation, Warning, TEXT("%s does not support event named %s"), *InModule->GetName(), *InEventName.ToString());
			return;
		}
	
		if (InModule->GetVM() == nullptr)
		{
			UE_LOG(LogAnimation, Warning, TEXT("%s does not contain a valid VM"), *InModule->GetName());
			return;
		}
	
		if (UAnimNextModule_EditorData* EditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UAnimNextModule_EditorData>(InModule))
		{
			if (EditorData->bVMRecompilationRequired)
			{
				UE_LOG(LogAnimation, Warning, TEXT("%s requires compilation - so invoking now"), *InModule->GetName());
				EditorData->RecompileVM();
			}
		
			if (InModule->CompilationState == EAnimNextRigVMAssetState::CompiledWithErrors)
			{
				UE_LOG(LogAnimation, Warning, TEXT("%s compilation finished with errors"), *InModule->GetName());
				return;
			}
		}
	
		FRigVMRuntimeSettings RuntimeSettings;
		RuntimeSettings.SetLogFunction([&OutMessages, ModuleName = InModule->GetName()](const FRigVMLogSettings& InLogSettings, const FRigVMExecuteContext* InContext, const FString& Message)
		{
			OutMessages.Add(Message);
		});
		InModule->GetRigVMExtendedExecuteContext().SetRuntimeSettings(RuntimeSettings);

		ERigVMExecuteResult Result = InModule->GetVM()->ExecuteVM(InModule->GetRigVMExtendedExecuteContext(), InEventName);
	
		InModule->GetRigVMExtendedExecuteContext().SetRuntimeSettings(FRigVMRuntimeSettings());

		bExecutionResult = Result == ERigVMExecuteResult::Succeeded;
	}
	
	UFUNCTION(BlueprintCallable, Category="UAFTest")
	static UAnimNextRigVMAsset* CreateAsset(TSubclassOf<UFactory> InAssetFactoryClass, const FName& InName)
	{
		if(InAssetFactoryClass.Get() == nullptr)
        {
			UE_LOG(LogAnimation, Warning, TEXT("Invalid InAssetFactoryClass in UUAFTestBlueprintLibrary::CreateAsset"));
			return nullptr;
		}

		UFactory* Factory = NewObject<UFactory>(GetTransientPackage(), InAssetFactoryClass.Get());
		if(Factory == nullptr)
        {
			UE_LOG(LogAnimation, Warning, TEXT("Failed to create Factory of class %s"), *InAssetFactoryClass.Get()->GetName());
			return nullptr;
        }
		
		if (!Factory->GetSupportedClass()->IsChildOf(UAnimNextRigVMAsset::StaticClass()))
		{
			UE_LOG(LogAnimation, Warning, TEXT("Factory %s provided to UUAFTestBlueprintLibrary::CreateAsset does not support a UAnimNextRigVMAsset-based asset"), *InAssetFactoryClass.Get()->GetName());
			return nullptr;
		}
		
		UAnimNextRigVMAsset* Asset = Cast<UAnimNextRigVMAsset>(Factory->FactoryCreateNew(Factory->GetSupportedClass(), GetTransientPackage(), InName, RF_Transient, nullptr, nullptr, NAME_None));
		
		return Asset;
	}
};
