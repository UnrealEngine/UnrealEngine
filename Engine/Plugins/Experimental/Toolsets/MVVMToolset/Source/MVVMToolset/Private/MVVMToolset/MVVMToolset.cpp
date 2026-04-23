// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVMToolset.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Bindings/MVVMConversionFunctionHelper.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Factories/BlueprintFactory.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/Kismet2NameValidators.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMViewModelBase.h"
#include "MVVMWidgetBlueprintExtension_View.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"



#include UE_INLINE_GENERATED_CPP_BY_NAME(MVVMToolset)

namespace
{
	bool GetPinTypeFromString(const FString& TypeName, FEdGraphPinType& OutPinType)
	{
		FName Category = NAME_None;

		if (TypeName.Equals(TEXT("bool"), ESearchCase::IgnoreCase) || TypeName.Equals(TEXT("boolean"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Boolean;
		}
		else if (TypeName.Equals(TEXT("int"), ESearchCase::IgnoreCase) || TypeName.Equals(TEXT("int32"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Int;
		}
		else if (TypeName.Equals(TEXT("int64"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Int64;
		}
		else if (TypeName.Equals(TEXT("float"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Float;
		}
		else if (TypeName.Equals(TEXT("double"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Double;
		}
		else if (TypeName.Equals(TEXT("string"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_String;
		}
		else if (TypeName.Equals(TEXT("text"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Text;
		}
		else if (TypeName.Equals(TEXT("name"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Name;
		}
		else if (TypeName.Equals(TEXT("byte"), ESearchCase::IgnoreCase))
		{
			Category = UEdGraphSchema_K2::PC_Byte;
		}

		if (Category.IsNone())
		{
			return false;
		}

		OutPinType = FEdGraphPinType(Category, NAME_None, nullptr, EPinContainerType::None, false, FEdGraphTerminalType());
		return true;
	}

	UBlueprint* LoadBlueprintAsset(const FString& AssetPath, FString& OutErrorReason)
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

		const FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(FSoftObjectPath(AssetPath));
		if (!AssetData.IsValid())
		{
			OutErrorReason = FString::Printf(TEXT("No asset found at path '%s'."), *AssetPath);
			return nullptr;
		}

		UBlueprint* Blueprint = Cast<UBlueprint>(AssetData.GetAsset());
		if (!Blueprint)
		{
			OutErrorReason = FString::Printf(TEXT("Failed to load Blueprint at '%s'."), *AssetPath);
			return nullptr;
		}
		return Blueprint;
	}

	bool SaveBlueprintAsset(UBlueprint* Blueprint, FString& OutErrorReason)
	{
		if (!IsValid(Blueprint))
		{
			OutErrorReason = FString::Printf(TEXT("Failed to save an empty blueprint."));
			return false;
		}

		UPackage* Package = Blueprint->GetPackage();
		FString PackageFilename;
		if (!FPackageName::TryConvertLongPackageNameToFilename(Package->GetName(), PackageFilename, FPackageName::GetAssetPackageExtension()))
		{
			OutErrorReason = FString::Printf(TEXT("Failed to save blueprint '%s'. Invalid package file path %s"), *Blueprint->GetName(), *PackageFilename);
			return false;
		}

		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Standalone;
		if (!UPackage::SavePackage(Package, Blueprint, *PackageFilename, SaveArgs))
		{
			OutErrorReason = FString::Printf(TEXT("Failed to save blueprint '%s'. Could not save to package file path %s"), *Blueprint->GetName(), *PackageFilename);
			return false;
		}
		return true;
	}


	UBlueprint* LoadViewModel(const FString& AssetPath, FString& ErrorReason)
	{
		UBlueprint* Blueprint = LoadBlueprintAsset(AssetPath, ErrorReason);
		if (!IsValid(Blueprint))
		{
			return nullptr ;
		}

		UClass* Class = Blueprint->ParentClass;
		if (Class == nullptr || !Class->IsChildOf<UMVVMViewModelBase>())
		{
			ErrorReason = FString::Printf(TEXT("Failed to load ViewModel '%s'. Blueprint asset does not derive UMVVMViewModelBase."), *AssetPath);
			return nullptr ;
		}

		return Blueprint;
	}

	UWidgetBlueprint* LoadWidgetBlueprint(const FString& AssetPath, FString& ErrorReason)
	{
		UBlueprint* Blueprint = LoadBlueprintAsset(AssetPath, ErrorReason);
		if (!IsValid(Blueprint))
		{
			return nullptr ;
		}

		UWidgetBlueprint* WidgetBlueprint = Cast<UWidgetBlueprint>(Blueprint);
		if (!IsValid(WidgetBlueprint))
		{
			ErrorReason = FString::Printf(TEXT("Failed to load widget blueprint '%s'. Asset is not a Widget Blueprint"), *AssetPath);
			return nullptr;
		}
		return WidgetBlueprint;
	}

	UMVVMBlueprintView* GetView(UWidgetBlueprint* WidgetBlueprint, FString& ErrorReason)
	{
		if (!IsValid(WidgetBlueprint))
		{
			return nullptr;
		}

		UMVVMWidgetBlueprintExtension_View* ExtensionView = UMVVMWidgetBlueprintExtension_View::GetExtension<UMVVMWidgetBlueprintExtension_View>(WidgetBlueprint);
		if (!IsValid(ExtensionView))
		{
			ErrorReason = FString::Printf(TEXT("Failed to load widget blueprint '%s'. Widget Blueprint missing UMVVMWidgetBlueprintExtension_View extension"), *WidgetBlueprint->GetName());
			return nullptr;
		}

		UMVVMBlueprintView* View = ExtensionView->GetBlueprintView();
		if (!IsValid(View))
		{
			ErrorReason = FString::Printf(TEXT("Failed to load widget blueprint '%s'. UMVVMWidgetBlueprintExtension_View missing Blueprint View instance"), *WidgetBlueprint->GetName());
			return nullptr;
		}

		return View;
	}

	TArray<FString> GetViewModelProperties(UBlueprint* ViewModel)
	{	
		TArray<FString> Properties;
		for (const FBPVariableDescription& BPVar : ViewModel->NewVariables)	
		{
			if (BPVar.HasMetaData(FBlueprintMetadata::MD_FieldNotify))
			{
				const FString PropertyName = BPVar.VarName.ToString();
				Properties.Add(PropertyName);
			}
		}
		return Properties;
	}

	FString GetPropertyPathAsString(UWidgetBlueprint* WidgetBlueprint, const FMVVMBlueprintPropertyPath& PropertyPath)
	{
		// TODO: inbestigate if this is sufficient enough for AI. Perhaps needs a JSON converter? 
		return PropertyPath.ToString(WidgetBlueprint, false, false);
	}
}

FString UMVVMToolset::CreateViewModel(const FString& ViewModelName, const FString& PackagePath, const FString& ParentClassName)
{
	UClass* ParentClass = UMVVMViewModelBase::StaticClass();
	if (!ParentClassName.IsEmpty())
	{
		UClass* FoundClass = FindObject<UClass>(nullptr, *ParentClassName);
		if (!FoundClass)
		{
			FoundClass = LoadObject<UClass>(nullptr, *ParentClassName);
		}
		if (!FoundClass || !FoundClass->IsChildOf(UMVVMViewModelBase::StaticClass()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. ParentClassName '%s' does not refer to a UMVVMViewModelBase subclass."), *ViewModelName, *ParentClassName));
			return FString();
		}
		ParentClass = FoundClass;
	}

	const FString FullPackageName = PackagePath / ViewModelName;
	FText PackageNameError;
	if(!FPackageName::IsValidLongPackageName(FullPackageName, false, &PackageNameError))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. Invalid package path '%s'. %s"), *ViewModelName, *FullPackageName, *(PackageNameError.ToString())));
		return FString();
	}

	if (FPackageName::DoesPackageExist(FullPackageName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. An asset already exists at '%s'."), *ViewModelName, *FullPackageName));
		return FString();
	}

	UPackage* Package = CreatePackage(*FullPackageName);
	if (!IsValid(Package))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. Failed to create package at '%s'."), *ViewModelName, *FullPackageName));
		return FString();
	}

	UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
	Factory->ParentClass = ParentClass;
	UBlueprint* Blueprint = Cast<UBlueprint>(Factory->FactoryCreateNew(UBlueprint::StaticClass(), Package, FName(*ViewModelName), RF_Public | RF_Standalone, nullptr, GWarn));
	if (!IsValid(Blueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. Blueprint '%s' could not be created."), *ViewModelName, *ParentClass->GetName()));
		Package->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		return FString();
	}

	FString ErrorReason;
	if (!SaveBlueprintAsset(Blueprint, ErrorReason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. %s"), *ViewModelName, *ErrorReason));
		if (Blueprint != nullptr)
		{
			Blueprint->ClearFlags(RF_Standalone);
			Blueprint->MarkAsGarbage();
		}
		Package->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		return FString();
	}

	FAssetRegistryModule::AssetCreated(Blueprint);
	return FullPackageName;
}

void UMVVMToolset::AddViewModelProperty(const FString& ViewModelAssetPath, const FString& PropertyName, const FString& PropertyType, const FString& DefaultValue)
{
	FString ErrorMessage;
	UBlueprint* ViewModel = LoadViewModel(ViewModelAssetPath, ErrorMessage);
	if (!IsValid(ViewModel))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set Viewmodel property '%s' on ViewModel '%s'. %s."), *PropertyName, *ViewModelAssetPath, *ErrorMessage));
		return;
	}

	FKismetNameValidator Validator(ViewModel);
	EValidatorResult Result = Validator.IsValid(PropertyName);
	if (Result != EValidatorResult::Ok)
	{
		ErrorMessage = FKismetNameValidator::GetErrorString(PropertyName, Result);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set Viewmodel property '%s' on ViewModel '%s'. %s"), *PropertyName, *ViewModelAssetPath, *ErrorMessage));
		return;
	}

	FEdGraphPinType PinType;
	if (!GetPinTypeFromString(PropertyType, PinType))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set Viewmodel property '%s' on ViewModel '%s'. Unsupported property type '%s'."), *PropertyName, *ViewModelAssetPath, *PropertyType));
		return;
	}

	if (!FBlueprintEditorUtils::AddMemberVariable(ViewModel, *PropertyName, PinType, DefaultValue))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add Viewmodel property '%s' on ViewModel '%s'. Property already exists."), *PropertyName, *ViewModelAssetPath));
		return;
	}

	// Mark variable with FieldNotify metadata
	FBlueprintEditorUtils::SetBlueprintVariableMetaData(ViewModel, *PropertyName, nullptr, FBlueprintMetadata::MD_FieldNotify, TEXT(""));
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(ViewModel);
}

TArray<FMVVMViewModelAssetDescription> UMVVMToolset::ListViewModels(const FString& SearchPath)
{
	FARFilter Filter;
	Filter.ClassPaths.Add(UMVVMViewModelBase::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;

	if (!SearchPath.IsEmpty())
	{
		Filter.PackagePaths.Add(FName(*SearchPath));
	}

	TArray<FAssetData> AssetList;
	UAssetRegistryHelpers::GetBlueprintAssets(Filter, AssetList);

	TArray<FMVVMViewModelAssetDescription> Results;
	for (const FAssetData& AssetData : AssetList)
	{
		FString ErrorMessage;
		UBlueprint* ViewModel = Cast<UBlueprint>(AssetData.GetAsset());
		if (!IsValid(ViewModel))
		{
			// TODO: Log a warning not error out
			//UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to load '%s'. %s"), *AssetData.GetObjectPathString()));
			continue;
		}

		FMVVMViewModelAssetDescription& Description = Results.Emplace_GetRef();
		Description.AssetName = ViewModel->GetName();
		Description.AssetPath = ViewModel->GetPathName();
		Description.Properties = GetViewModelProperties(ViewModel);
	}

	return Results;
}

TArray<FString> UMVVMToolset::ListViewModelProperties(const FString& ViewModelAssetPath)
{
	FString ErrorMessage;
	UBlueprint* ViewModel = LoadViewModel(ViewModelAssetPath, ErrorMessage);
	if (!IsValid(ViewModel))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list Viewmodel properties '%s'. %s."), *ViewModelAssetPath, *ErrorMessage));
		return TArray<FString>();
	}

	return GetViewModelProperties(ViewModel);
}

TArray<FString> UMVVMToolset::ListWidgetViewModels(const FString& WidgetAssetPath)
{	
	FString ErrorMessage;
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprint(WidgetAssetPath, ErrorMessage);
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list Viewmodels used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return TArray<FString>();
	}
	
	UMVVMBlueprintView* View = GetView(WidgetBlueprint, ErrorMessage);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list Viewmodels used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return TArray<FString>();
	}

	TArray<FString> ViewModels;
	for(const FMVVMBlueprintViewModelContext& ViewModelContext : View->GetViewModels())
	{
		if (UClass* Class = ViewModelContext.GetViewModelClass())
		{
			ViewModels.Add(Class->GetPathName()); 
		}
	}
	return ViewModels;
}

TArray<FMVVMViewBindingDescription> UMVVMToolset::ListWidgetViewBindings(const FString& WidgetAssetPath)
{	
	TArray<FMVVMViewBindingDescription> OutBindingDescriptions;

	FString ErrorMessage;
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprint(WidgetAssetPath, ErrorMessage);
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list View Bindings used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return OutBindingDescriptions;
	}
	
	UMVVMBlueprintView* View = GetView(WidgetBlueprint, ErrorMessage);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list View Bindings used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return OutBindingDescriptions;
	}

	for (const FMVVMBlueprintViewBinding& Binding : View->GetBindings())
	{
		FMVVMViewBindingDescription& Description = OutBindingDescriptions.Emplace_GetRef();
		UMVVMBlueprintViewConversionFunction* SourceConversionFunction = Binding.Conversion.GetConversionFunction(true);
		UMVVMBlueprintViewConversionFunction* DestinationConversionFunction = Binding.Conversion.GetConversionFunction(false);

		Description.BindingId = Binding.BindingId.ToString(); //useful to support binding Id as a parameter into binding edit API
		Description.BindingType = Binding.BindingType;
		Description.SourcePath = GetPropertyPathAsString(WidgetBlueprint, Binding.SourcePath);
		Description.DestinationPath = GetPropertyPathAsString(WidgetBlueprint, Binding.DestinationPath);

		auto GatherConversionParameters = [WidgetBlueprint](UMVVMBlueprintViewConversionFunction* ConversionFunction, TArray<FMVVMViewConversionParameterDescription>& OutDescriptions)
		{
			for (const FMVVMBlueprintPin& Pin : ConversionFunction->GetPins())
			{
				FMVVMBlueprintPinId PinId = Pin.GetId();
				
				UEdGraphPin* GraphPin = ConversionFunction->GetOrCreateGraphPin(const_cast<UWidgetBlueprint*>(WidgetBlueprint), PinId);
				if (Pin.IsInputPin(GraphPin))
				{
					FMVVMBlueprintPropertyPath PinPath = UE::MVVM::ConversionFunctionHelper::GetPropertyPathForPin(WidgetBlueprint, GraphPin, false);

					FMVVMViewConversionParameterDescription& PinDescription = OutDescriptions.Emplace_GetRef();
					PinDescription.Name = PinId.GetNames().Num() > 0 ? PinId.GetNames().Last().ToString() : FString();
					if (!PinPath.IsValid())
					{
						// get full binding path
						PinDescription.Value = GetPropertyPathAsString(WidgetBlueprint, PinPath);
					}
					else
					{
						// get literal value as string
						PinDescription.Value = Pin.GetValueAsString(WidgetBlueprint->SkeletonGeneratedClass);
					}
				}
			}
		};

		// If either source or destination uses a conversion function, set this as such
		if (IsValid(SourceConversionFunction))
		{
			Description.SourcePath = SourceConversionFunction->GetConversionFunction().ToString();
			GatherConversionParameters(SourceConversionFunction, Description.SourceConversionParameters);
		}
		if(IsValid(DestinationConversionFunction))
		{
			Description.DestinationPath= DestinationConversionFunction->GetConversionFunction().ToString();
			GatherConversionParameters(DestinationConversionFunction, Description.DestinationConversionParameters);
		}
	}

	return OutBindingDescriptions;
}

TArray<FMVVMViewEventDescription> UMVVMToolset::ListWidgetViewEvents(const FString& WidgetAssetPath)
{	
	TArray<FMVVMViewEventDescription> OutEventDescriptions;

	FString ErrorMessage;
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprint(WidgetAssetPath, ErrorMessage);
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list View Events used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return OutEventDescriptions;
	}
	
	UMVVMBlueprintView* View = GetView(WidgetBlueprint, ErrorMessage);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list View Events used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return OutEventDescriptions;
	}

	for (UMVVMBlueprintViewEvent* Event : View->GetEvents())
	{
		// TODO: Incomplete description. Ensure the details are enough for AI to query edits
		FMVVMViewEventDescription& Description = OutEventDescriptions.Emplace_GetRef();
		Description.Event = Event;
	}
	return OutEventDescriptions;
}

TArray<FMVVMViewConditionDescription> UMVVMToolset::ListWidgetViewConditions(const FString& WidgetAssetPath)
{	
	TArray<FMVVMViewConditionDescription> OutConditionDescriptions;

	FString ErrorMessage;
	UWidgetBlueprint* WidgetBlueprint = LoadWidgetBlueprint(WidgetAssetPath, ErrorMessage);
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list View Conditions used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return OutConditionDescriptions;
	}
	
	UMVVMBlueprintView* View = GetView(WidgetBlueprint, ErrorMessage);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list View Conditions used by widget '%s'. %s."), *WidgetAssetPath, *ErrorMessage));
		return OutConditionDescriptions;
	}

	for (UMVVMBlueprintViewCondition* Condition : View->GetConditions())
	{
		// TODO: Incomplete description. Ensure the details are enough for AI to query edits
		FMVVMViewConditionDescription& Description = OutConditionDescriptions.Emplace_GetRef();
		Description.Condition = Condition;
	}
	return OutConditionDescriptions;
}


