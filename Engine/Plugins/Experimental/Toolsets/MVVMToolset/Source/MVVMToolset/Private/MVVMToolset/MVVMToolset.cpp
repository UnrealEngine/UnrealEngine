// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVMToolset.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BlueprintEditorLibrary.h"
#include "Bindings/MVVMBindingHelper.h"
#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Blueprint/WidgetTree.h"
#include "Editor/EditorEngine.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Extensions/WidgetBlueprintGeneratedClassExtension.h"
#include "Factories/BlueprintFactory.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/KismetNameValidators.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMBlueprintViewEvent.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMViewModelBase.h"
#include "MVVMWidgetBlueprintExtension_View.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/ToolsetLibrary.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MVVMToolset)

extern UNREALED_API UEditorEngine* GEditor;

namespace
{
	UMVVMBlueprintView* GetWidgetView(UWidgetBlueprint* WidgetBlueprint)
	{
		if (!IsValid(WidgetBlueprint))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to get MVVM view for invalid widget blueprint."));
			return nullptr;
		}

		UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
		if (!IsValid(MVVMEditorSubsystem))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get MVVM View for widget %s. UMVVMEditorSubsystem not loaded."), *WidgetBlueprint->GetName()));
			return nullptr;

		}

		UMVVMBlueprintView* View = MVVMEditorSubsystem->RequestView(WidgetBlueprint);
		if (!IsValid(View))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get MVVM view for widget blueprint '%s'. UMVVMWidgetBlueprintExtension_View missing Blueprint View instance"), *WidgetBlueprint->GetName()));
			return nullptr;
		}

		return View;
	}

	bool FindPropertyChainFromPath(UStruct* InStruct, const FString& Path, TArray<FProperty*>& OutChain, FString& OutError)
	{
		OutChain.Reset();

		TArray<FString> Segments;
		Path.ParseIntoArray(Segments, TEXT("."));

		UStruct* CurrentStruct = InStruct;

		for (const FString& Segment : Segments)
		{
			if (!CurrentStruct)
			{
				OutChain.Reset();
				return false;
			}

			FProperty* Found = CurrentStruct->FindPropertyByName(FName(*Segment));
			if (!Found)
			{
				if (Segment.Contains(":"))
				{
					FString LeftStr;
					FString RightStr;
					Segment.Split(":", &LeftStr, &RightStr);
					OutError = FString::Printf(TEXT("Cannot find property '%s'. If %s is meant to be a conversion function, use the ConversionName parameter instead to set it."), *Segment, *RightStr);
				}
				else if (Path.Contains(":"))
				{
					FString LeftStr;
					FString RightStr;
					Path.Split(":", &LeftStr, &RightStr);
					OutError = FString::Printf(TEXT("Cannot parse path '%s'. If %s is meant to be a conversion function, use the ConversionName parameter instead to set it."), *Path, *RightStr);
				}
				else
				{
					TArray<FString> Fields;
					for (TFieldIterator<FProperty> It(CurrentStruct, EFieldIterationFlags::IncludeSuper); It; ++It)
					{
						FProperty* Property = *It;
						Fields.Add(Property->GetName());
					}
					OutError = FString::Printf(TEXT("Cannot find property '%s'. Valid alternatives: %s"), *Segment, *FString::Join(Fields, TEXT(", ")));
				}
				OutChain.Reset();
				return false;
			}

			OutChain.Add(Found);

			if (FStructProperty* StructProp = CastField<FStructProperty>(Found))
			{
				CurrentStruct = StructProp->Struct;
			}
			else if (FObjectProperty* ObjProp = CastField<FObjectProperty>(Found))
			{
				CurrentStruct = ObjProp->PropertyClass;
			}
			else
			{
				CurrentStruct = nullptr; // leaf 
			}
		}

		return !OutChain.IsEmpty();
	}

	FMVVMBlueprintPropertyPath GetPropertyPath(UWidgetBlueprint* WidgetBlueprint, UObject* Context, const FString& PropertyPath, FString& OutError)
	{
		if (WidgetBlueprint == nullptr)
		{
			OutError = FString::Printf(TEXT("Null WidgetBlueprint."));
			return FMVVMBlueprintPropertyPath();
		}

		if (Context == nullptr)
		{
			TArray<FProperty*> PropertyChain;
			if (!FindPropertyChainFromPath(WidgetBlueprint->GeneratedClass, PropertyPath, PropertyChain, OutError))
			{
				if (OutError.IsEmpty())
				{
					OutError = FString::Printf(TEXT("Invalid property path '%s'. Property does not exist in widget '%s'"), *PropertyPath, *WidgetBlueprint->GetName());
				}
				return FMVVMBlueprintPropertyPath();
			}

			// Get path to Widget Blueprint property
			FMVVMBlueprintPropertyPath BlueprintPropertyPath;
			BlueprintPropertyPath.SetSelfContext();
			for (FProperty* Property : PropertyChain)
			{
				BlueprintPropertyPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(Property));
			}
			return BlueprintPropertyPath;
		}

		if (UWidget* Widget = Cast<UWidget>(Context))
		{
			TArray<FProperty*> PropertyChain;
			if (!FindPropertyChainFromPath(Widget->GetClass(), PropertyPath, PropertyChain, OutError))
			{
				if (OutError.IsEmpty())
				{
					OutError = FString::Printf(TEXT("Invalid property path '%s'. Property does not exist in '%s'"), *PropertyPath, *Widget->GetName());
				}
				return FMVVMBlueprintPropertyPath();
			}

			// Get path to Widget property
			FMVVMBlueprintPropertyPath BlueprintPropertyPath;
			BlueprintPropertyPath.SetWidgetName(Widget->GetFName());
			for (FProperty* Property : PropertyChain)
			{
				BlueprintPropertyPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(Property));
			}
			return BlueprintPropertyPath;
		}

		if (UClass* ViewModelClass = Cast<UClass>(Context))
		{
			TArray<FProperty*> PropertyChain;
			if (!FindPropertyChainFromPath(ViewModelClass, PropertyPath, PropertyChain, OutError))
			{
				if (OutError.IsEmpty())
				{
					OutError = FString::Printf(TEXT("Invalid property path '%s'. Property does not exist in '%s'"), *PropertyPath, *ViewModelClass->GetName());
				}
				return FMVVMBlueprintPropertyPath();
			}

			// Get path to Widget View Model property
			UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
			if (!IsValid(View))
			{
				OutError = FString::Printf(TEXT("Invalid MVVM View."));
				return FMVVMBlueprintPropertyPath();
			}

			FGuid ViewModelId;
			for (const FMVVMBlueprintViewModelContext& ViewModelContext : View->GetViewModels())
			{
				if (Context == ViewModelContext.GetViewModelClass())
				{
					ViewModelId = ViewModelContext.GetViewModelId();
					break;
				}
			}

			if (!ViewModelId.IsValid())
			{
				OutError = FString::Printf(TEXT("ViewModel class '%s' not on widget blueprint %s."), *ViewModelClass->GetName(), *WidgetBlueprint->GetName());
				return FMVVMBlueprintPropertyPath();
			}

			FMVVMBlueprintPropertyPath BlueprintPropertyPath;
			BlueprintPropertyPath.SetViewModelId(ViewModelId);
			for (FProperty* Property : PropertyChain)
			{
				BlueprintPropertyPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(Property));
			}
			return BlueprintPropertyPath;
		}


		OutError = FString::Printf(TEXT("Invalid Context '%s'. Must derive UWidget, UClass or be null."), *Context->GetName());
		return FMVVMBlueprintPropertyPath();
	}

	void TryAutoConvertBindingFromSourceToDestination(UWidgetBlueprint* WidgetBlueprint, FMVVMBlueprintViewBinding& Binding, FName ConversionName)
	{
		const FMVVMBlueprintPropertyPath SourcePath = Binding.SourcePath;
		const FMVVMBlueprintPropertyPath DestinationPath = Binding.DestinationPath;

		if (!SourcePath.IsValid() || !DestinationPath.IsValid())
		{
			return;
		}

		const FProperty* SourceProperty = nullptr;
		const FProperty* DestinationProperty = nullptr;

		const TArray<UE::MVVM::FMVVMConstFieldVariant> SourceFields = SourcePath.GetCompleteFields(WidgetBlueprint);
		if (SourceFields.Num() > 0 && SourceFields.Last().IsProperty())
		{
			SourceProperty = SourceFields.Last().GetProperty();
		}

		const TArray<UE::MVVM::FMVVMConstFieldVariant> DestinationFields = DestinationPath.GetCompleteFields(WidgetBlueprint);
		if (DestinationFields.Num() > 0 && DestinationFields.Last().IsProperty())
		{
			DestinationProperty = DestinationFields.Last().GetProperty();
		}

		if (SourceProperty == nullptr || DestinationProperty == nullptr)
		{
			// One binding is null, can not convert
			return;
		}

		if (UE::MVVM::BindingHelper::ArePropertiesCompatible(SourceProperty, DestinationProperty))
		{
			// if properties are compatible, no work to do
			return;
		}

		UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
		if (!IsValid(MVVMEditorSubsystem))
		{
			return;
		}

		UE::MVVM::FConversionFunctionValue SourceConversionFunction;
		FMVVMBlueprintPinId SourceArgumentPin;

		const TArray<UE::MVVM::FConversionFunctionValue> ConversionFunctions = MVVMEditorSubsystem->GetConversionFunctions(WidgetBlueprint, SourceProperty, DestinationProperty);
		if (!ConversionName.IsNone())
		{
			for (const UE::MVVM::FConversionFunctionValue& ConversionFunction : ConversionFunctions)
			{
				if (ConversionName == ConversionFunction.GetFName())
				{
					const TArray<FMVVMBlueprintPinId> ArgumentPins = MVVMEditorSubsystem->GetConversionFunctionPins(WidgetBlueprint, ConversionFunction, SourceProperty);
					if (!ArgumentPins.IsEmpty())
					{
						SourceArgumentPin = ArgumentPins[0];
					}
					SourceConversionFunction = ConversionFunction;
					break;
				}
			}
		}
		else
		{
			for (const UE::MVVM::FConversionFunctionValue& ConversionFunction : ConversionFunctions)
			{
				// Find conversions that have a source argument type and a destination return type
				const TArray<FMVVMBlueprintPinId> ArgumentPins = MVVMEditorSubsystem->GetConversionFunctionPins(WidgetBlueprint, ConversionFunction, SourceProperty);
				if (!ArgumentPins.IsEmpty())
				{
					SourceConversionFunction = ConversionFunction;
					SourceArgumentPin = ArgumentPins[0];
					break;
				}
			}
		}

		//Bind conversion function argument to the source path
		FMVVMBlueprintFunctionReference FunctionReference = SourceConversionFunction.IsFunction()
			? FMVVMBlueprintFunctionReference(WidgetBlueprint, SourceConversionFunction.GetFunction())
			: FMVVMBlueprintFunctionReference(SourceConversionFunction.GetNode());

		MVVMEditorSubsystem->SetSourceToDestinationConversionFunction(WidgetBlueprint, Binding, FunctionReference);
		
		if (SourceArgumentPin.IsValid())
		{
			MVVMEditorSubsystem->SetPathForConversionFunctionArgument(WidgetBlueprint, Binding, SourceArgumentPin, SourcePath, true);
		}
	}

	void BuildPropertyChains_Recursive(const UStruct* Struct, TArray<const FProperty*>& Property, TArray<TArray<const FProperty*>>& OutPropertyChain)
      {
          for (TFieldIterator<FProperty> It(Struct); It; ++It)
          {
              const FProperty* CurrentProperty = *It;
              Property.Add(CurrentProperty);
              OutPropertyChain.Add(Property);

              if (const FStructProperty* StructProp = CastField<FStructProperty>(CurrentProperty))
              {
                  BuildPropertyChains_Recursive(StructProp->Struct, Property, OutPropertyChain);
              }

              Property.Pop();
          }
      }
}

TArray<FName> UMVVMToolset::GetToolsToHide(const TSharedRef<UE::ToolsetRegistry::IToolsetPermissionProvider>& Provider) const
{
	if (!Provider->IsRestricted())
	{
		return {};
	}

	// CreateViewModel authors a new asset, which a restricted host shouldn't offer.
	return { GET_FUNCTION_NAME_CHECKED(UMVVMToolset, CreateViewModel) };
}

void UMVVMToolset::FixupMVVMData(UWidgetBlueprint* WidgetBlueprint)
{
	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to Fixup MVVM data widget '%s'. Invalid MVVM View."), *WidgetBlueprint->GetPathName()));
		return;
	}
		
	View->RecreateGeneratedGraphs();
}

UBlueprint* UMVVMToolset::CreateViewModel(const FString& ViewModelName, const FString& PackagePath, UClass* ParentClass)
{
	if (ParentClass == nullptr)
	{
		ParentClass = UMVVMViewModelBase::StaticClass();
	}

	if (!ParentClass  || !ParentClass->IsChildOf(UMVVMViewModelBase::StaticClass()))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. ParentClassName '%s' does not refer to a UMVVMViewModelBase subclass."), *ViewModelName, ParentClass ? *ParentClass->GetName() : TEXT("null")));
		return nullptr;
	}

	if (!UToolsetLibrary::IsClassAllowed(ParentClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("CreateViewModel: ParentClass '%s' is not permitted in this project."), *ParentClass->GetName()));
		return nullptr;
	}

	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("CreateViewModel: Not supported during PIE.")));
		return nullptr;
	}

	const FString FullPackageName = PackagePath / ViewModelName;
	FText PackageNameError;
	if(!FPackageName::IsValidLongPackageName(FullPackageName, false, &PackageNameError))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. Invalid package path '%s'. %s"), *ViewModelName, *FullPackageName, *(PackageNameError.ToString())));
		return nullptr;
	}

	if (FPackageName::DoesPackageExist(FullPackageName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. An asset already exists at '%s'."), *ViewModelName, *FullPackageName));
		return nullptr;
	}

	UPackage* Package = CreatePackage(*FullPackageName);
	if (!IsValid(Package))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. Failed to create package at '%s'."), *ViewModelName, *FullPackageName));
		return nullptr;
	}

	UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
	Factory->ParentClass = ParentClass;
	UBlueprint* Blueprint = Cast<UBlueprint>(Factory->FactoryCreateNew(UBlueprint::StaticClass(), Package, FName(*ViewModelName), RF_Public | RF_Standalone, nullptr, GWarn));
	if (!IsValid(Blueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create ViewModel '%s'. Blueprint '%s' could not be created."), *ViewModelName, *ParentClass->GetName()));
		Package->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		return nullptr;
	}

	FAssetRegistryModule::AssetCreated(Blueprint);
	return Blueprint;
}

void UMVVMToolset::AddViewModelProperty(UBlueprint* ViewModel, const FString& PropertyName, const FString& PropertyType, const FString& DefaultValue)
{
	if (!IsValid(ViewModel))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add ViewModel property '%s'. Invalid ViewModel."), *PropertyName));
		return;
	}

	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddViewModelProperty: Not supported during PIE."));
		return;
	}

	FKismetNameValidator Validator(ViewModel);
	EValidatorResult Result = Validator.IsValid(PropertyName);
	if (Result != EValidatorResult::Ok)
	{
		const FString ErrorMessage = FKismetNameValidator::GetErrorString(PropertyName, Result);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add ViewModel property '%s' on ViewModel '%s'. %s"), *PropertyName, *ViewModel->GetPathName(), *ErrorMessage));
		return;
	}

	FName PinTypeCategory = *PropertyType;
	FName PinTypeSubCategory = NAME_None;

	// Add support for float/double. PC_Real is the pin category, Float and Double are the SubCategory
	if (PropertyType == UEdGraphSchema_K2::PC_Float || PropertyType == UEdGraphSchema_K2::PC_Double)
	{
		PinTypeCategory = UEdGraphSchema_K2::PC_Real;
		PinTypeSubCategory = *PropertyType;
	}

	FEdGraphPinType PinType = UBlueprintEditorLibrary::GetBasicTypeByName(PinTypeCategory);
	if (!PinTypeSubCategory.IsNone())
	{
		PinType.PinSubCategory = PinTypeSubCategory;
	}
	
	// GetBasicTypeByName defaults to int. If int was not provided, fail
	if (PinType.PinCategory == UEdGraphSchema_K2::PC_Int && PropertyType != UEdGraphSchema_K2::PC_Int)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add ViewModel property '%s' on ViewModel '%s'. Unsupported property type '%s'"), *PropertyName, *ViewModel->GetPathName(), *PropertyType));
		return;
	}

	if (!FBlueprintEditorUtils::AddMemberVariable(ViewModel, *PropertyName, PinType, DefaultValue))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add ViewModel property '%s' on ViewModel '%s'."), *PropertyName, *ViewModel->GetPathName()));
		return;
	}

	// Mark variable with FieldNotify metadata
	FBlueprintEditorUtils::SetBlueprintVariableMetaData(ViewModel, *PropertyName, nullptr, FBlueprintMetadata::MD_FieldNotify, TEXT(""));
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(ViewModel);
}

TArray<UClass*> UMVVMToolset::ListViewModels(const FString& SearchPath)
{
	// Get native ViewModels
	TArray<UClass*> Results;
	GetDerivedClasses(UMVVMViewModelBase::StaticClass(), Results, /*bRecursive=*/true);

	// Get Blueprint ViewModels

	FARFilter Filter;
	Filter.ClassPaths.Add(UMVVMViewModelBase::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;

	if (!SearchPath.IsEmpty())
	{
		Filter.PackagePaths.Add(FName(*SearchPath));
	}

	TArray<FAssetData> AssetList;
	UAssetRegistryHelpers::GetBlueprintAssets(Filter, AssetList);
	for (const FAssetData& AssetData : AssetList)
	{
		Results.Add(AssetData.GetClass());
	}

	// Only surface viewmodels the creator is permitted to use, matching the class gate on
	// AddViewModelToWidget so the agent isn't steered toward classes it can't add.
	Results.RemoveAll([](const UClass* Class) { return !UToolsetLibrary::IsClassAllowed(Class); });

	return Results;
}

TArray<UClass*> UMVVMToolset::ListWidgetViewModels(UWidgetBlueprint* WidgetBlueprint)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to list ViewModels. Invalid widget blueprint."));
		return TArray<UClass*>();
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to list ViewModels used by widget '%s'. Invalid MVVM View."), *WidgetBlueprint->GetPathName()));
		return TArray<UClass*>();
	}

	TArray<UClass*> Results;
	for(const FMVVMBlueprintViewModelContext& ViewModelContext : View->GetViewModels())
	{
		if (UClass* Class = ViewModelContext.GetViewModelClass())
		{
			Results.Add(Class);
		}
	}
	return Results;
}

void UMVVMToolset::AddViewModelToWidget(UWidgetBlueprint* WidgetBlueprint, UClass* ViewModelClass)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to add ViewModel to widget. Invalid widget blueprint."));
		return;
	}

	if (!ViewModelClass)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddViewModelToWidget: ViewModelClass is required."));
		return;
	}

	if (!UToolsetLibrary::IsClassAllowed(ViewModelClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("AddViewModelToWidget: ViewModelClass '%s' is not permitted in this project."), *ViewModelClass->GetName()));
		return;
	}

	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AddViewModelToWidget: Not supported during PIE."));
		return;
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add ViewModel to widget '%s'. Invalid MVVM View."), *WidgetBlueprint->GetPathName()));
		return;
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove binding. UMVVMEditorSubsystem not loaded.")));
		return;
	}

	MVVMEditorSubsystem->AddViewModel(WidgetBlueprint, ViewModelClass);
}

TArray<FMVVMBlueprintViewBinding> UMVVMToolset::ListWidgetViewBindings(UWidgetBlueprint* WidgetBlueprint)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to list view bindings. Invalid widget blueprint."));
		return TArray<FMVVMBlueprintViewBinding>();
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get View for widget '%s'."), *WidgetBlueprint->GetPathName()));
		return TArray<FMVVMBlueprintViewBinding>();
	}

	return TArray<FMVVMBlueprintViewBinding>(View->GetBindings());
}

void UMVVMToolset::RemoveWidgetViewBinding(UWidgetBlueprint* WidgetBlueprint, const FGuid& BindingId)
{
	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("RemoveWidgetViewBinding: Not supported during PIE."));
		return;
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove binding. UMVVMEditorSubsystem not loaded.")));
		return;
	}

	FString ErrorMessage;
	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove binding. Invalid MVVM View")));
		return;
	}

	FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingId);
	if (Binding == nullptr)
	{	
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove binding. Invalid BindingId '%s'."), *BindingId.ToString()));
		return;
	}

	MVVMEditorSubsystem->RemoveBinding(WidgetBlueprint, *Binding);
	if (View->GetBinding(BindingId) != nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove binding due to an unknown reason.")));
	}
}

void UMVVMToolset::SetWidgetViewBindingEnabled(UWidgetBlueprint* WidgetBlueprint, const FGuid& BindingID, bool bEnabled, bool bCompile)
{
	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set binding enabled state. UMVVMEditorSubsystem not loaded.")));
		return;
	}
	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetWidgetViewBindingEnabled: Not supported during PIE."));
		return;
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set binding enabled state. Invalid MVVM View")));
		return;
	}

	FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingID);
	if (Binding == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set binding enabled state. Invalid BindingId '%s'."), *BindingID.ToString()));
		return;
	}

	MVVMEditorSubsystem->SetEnabledForBinding(WidgetBlueprint, *Binding, bEnabled);
	MVVMEditorSubsystem->SetCompileForBinding(WidgetBlueprint, *Binding, bCompile);
}

FGuid UMVVMToolset::CreateViewBinding(UWidgetBlueprint* WidgetBlueprint, UObject* SourceContext, const FString& SourcePropertyPath, UObject* DestinationContext, const FString& DestinationPropertyPath, FName ConversionName)
{
	FString Error;

	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to create view binding. Invalid widget blueprint."));
		return FGuid();
	}

	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateViewBinding: Not supported during PIE."));
		return FGuid();
	}

	const FMVVMBlueprintPropertyPath SourcePath = GetPropertyPath(WidgetBlueprint, SourceContext, SourcePropertyPath, Error);
	if(!SourcePath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. Invalid SourcePropertyPath. Reason: %s"), *Error));
		return FGuid();
	}

	const FMVVMBlueprintPropertyPath DestinationPath = GetPropertyPath(WidgetBlueprint, DestinationContext, DestinationPropertyPath, Error);
	if(!DestinationPath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. Invalid DestinationPropertyPath. Reason: %s"), *Error));
		return FGuid();
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create binding. UMVVMEditorSubsystem not loaded.")));
		return FGuid();
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create binding. Missing View.")));
		return FGuid();
	}

	FMVVMBlueprintViewBinding& NewBinding = MVVMEditorSubsystem->AddBinding(WidgetBlueprint);
	MVVMEditorSubsystem->SetSourcePathForBinding(WidgetBlueprint, NewBinding, SourcePath);
	MVVMEditorSubsystem->SetDestinationPathForBinding(WidgetBlueprint, NewBinding, DestinationPath, true);

	TryAutoConvertBindingFromSourceToDestination(WidgetBlueprint, NewBinding, ConversionName);
	return NewBinding.BindingId;
}

FMVVMViewConfig UMVVMToolset::GetWidgetViewConfig(UWidgetBlueprint* WidgetBlueprint)
{
	FMVVMViewConfig OutConfiguration;
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to get View Config. Invalid widget blueprint."));
		return OutConfiguration;
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get View Config for widget '%s'. UMVVMEditorSubsystem not loaded."), *WidgetBlueprint->GetPathName()));
		return OutConfiguration;
	}

	UMVVMBlueprintView* View = MVVMEditorSubsystem->GetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get View Config for widget '%s'. No MVVM View on the widget blueprint."), *WidgetBlueprint->GetPathName()));
		return OutConfiguration;
	}

	UMVVMBlueprintViewSettings* ViewSettings = View->GetSettings();
	if (!IsValid(ViewSettings))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get View Config for widget '%s'. Configuration missing on View."), *WidgetBlueprint->GetPathName()));
		return OutConfiguration;
	}

	OutConfiguration.bInitializeSourcesOnConstruct = ViewSettings->bInitializeSourcesOnConstruct;
	OutConfiguration.bInitializeBindingsOnConstruct = ViewSettings->bInitializeBindingsOnConstruct;
	OutConfiguration.bInitializeEventsOnConstruct = ViewSettings->bInitializeEventsOnConstruct;
	OutConfiguration.bCreateViewWithoutBindings = ViewSettings->bCreateViewWithoutBindings;
	return OutConfiguration;
}

void UMVVMToolset::SetWidgetViewConfig(UWidgetBlueprint* WidgetBlueprint, const FMVVMViewConfig& Configuration)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to set View Config. Invalid widget blueprint."));
		return;
	}

	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetWidgetViewConfig: Not supported during PIE."));
		return;
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set View Config for widget '%s'. No MVVM View on the widget blueprint."), *WidgetBlueprint->GetPathName()));
		return;
	}

	UMVVMBlueprintViewSettings* ViewSettings = View->GetSettings();
	if (!IsValid(ViewSettings))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set View Config for widget '%s'. Configuration missing on View."), *WidgetBlueprint->GetPathName()));
		return;
	}

	// Mirror UMVVMBlueprintViewSettings' EditCondition: Bindings cannot auto-init if Sources won't.
	const bool bClampedInitializeBindings = Configuration.bInitializeBindingsOnConstruct && Configuration.bInitializeSourcesOnConstruct;
	if (bClampedInitializeBindings != Configuration.bInitializeBindingsOnConstruct)
	{
		UE_LOG(LogTemp, Warning, TEXT("SetWidgetViewConfig on '%s': bInitializeBindingsOnConstruct forced to false because bInitializeSourcesOnConstruct is false."), *WidgetBlueprint->GetPathName());
	}

	WidgetBlueprint->Modify();
	View->Modify();
	ViewSettings->Modify();

	ViewSettings->bInitializeSourcesOnConstruct = Configuration.bInitializeSourcesOnConstruct;
	ViewSettings->bInitializeBindingsOnConstruct = bClampedInitializeBindings;
	ViewSettings->bInitializeEventsOnConstruct = Configuration.bInitializeEventsOnConstruct;
	ViewSettings->bCreateViewWithoutBindings = Configuration.bCreateViewWithoutBindings;

	// Only notify property-change listeners when the UMG Designer is opened to update the detail panel
	if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
	{
		if (AssetEditorSubsystem->FindEditorForAsset(WidgetBlueprint, /*bFocusIfOpen=*/false) != nullptr)
		{
			FPropertyChangedEvent ChangedEvent(nullptr, EPropertyChangeType::ValueSet);
			ViewSettings->PostEditChangeProperty(ChangedEvent);
		}
	}

	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBlueprint);
}

TArray<FMVVMViewConversionFunctionDescription> UMVVMToolset::ListConversionFunctions(UWidgetBlueprint* WidgetBlueprint)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to get available conversion functions for widget. Invalid widget blueprint."));
		return TArray<FMVVMViewConversionFunctionDescription>();
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get available conversion functions for widget %s. UMVVMEditorSubsystem not loaded."), *WidgetBlueprint->GetName()));
		return TArray<FMVVMViewConversionFunctionDescription>();
	}
	
	TArray<FMVVMViewConversionFunctionDescription> Results;
	for (const UE::MVVM::FConversionFunctionValue& ConversionFunction : MVVMEditorSubsystem->GetConversionFunctions(WidgetBlueprint, nullptr, nullptr))
	{
		FMVVMViewConversionFunctionDescription& Description = Results.Emplace_GetRef();
		Description.ConversionFunction = ConversionFunction.GetFunction();
		Description.ConversionNode = ConversionFunction.GetNode();
	}
	return Results;
}

TArray<FMVVMViewEventBindingDescription> UMVVMToolset::ListWidgetViewEventBindings(UWidgetBlueprint* WidgetBlueprint)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to list view event bindings for null widget")));
		return TArray<FMVVMViewEventBindingDescription>();
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to list view event bindings for widget '%s'. Invalid MVVM View."), *WidgetBlueprint->GetPathName()));
		return TArray<FMVVMViewEventBindingDescription>();
	}

	TArray<FMVVMViewEventBindingDescription> Results;
	for (UMVVMBlueprintViewEvent* Event : View->GetEvents())
	{
		if (!IsValid(Event))
		{
			continue;
		}

		const FMVVMBlueprintPropertyPath& EventPath = Event->GetEventPath();
		const FMVVMBlueprintPropertyPath& DestinationPath = Event->GetDestinationPath();

		FMVVMViewEventBindingDescription& Description = Results.Emplace_GetRef();
		Description.Event = Event;
		Description.DisplayName = Event->GetDisplayName(true).ToString();
		Description.EventPath = EventPath.ToString(WidgetBlueprint, false, false);
		Description.DestinationPath = DestinationPath.ToString(WidgetBlueprint, false, false);
		Description.EventWidgetName = EventPath.GetWidgetName();
		Description.EventViewModelId = EventPath.GetViewModelId();
		Description.bEnabled = Event->bEnabled;
	}

	return Results;
}

UMVVMBlueprintViewEvent* UMVVMToolset::CreateViewEventBinding(UWidgetBlueprint* WidgetBlueprint, UObject* EventContext, const FString& EventPropertyPath, UObject* DestinationContext, const FString& DestinationPropertyPath)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get Create view binding for null widget")));
		return nullptr;
	}

	FString Error;
	const FMVVMBlueprintPropertyPath EventPath = GetPropertyPath(WidgetBlueprint, EventContext, EventPropertyPath, Error);
	if(!EventPath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. %s"), *Error));
		return nullptr;
	}

	const FMVVMBlueprintPropertyPath DestinationPath = GetPropertyPath(WidgetBlueprint, DestinationContext, DestinationPropertyPath, Error);
	if(!DestinationPath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. %s"), *Error));
		return nullptr;
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create binding. UMVVMEditorSubsystem not loaded.")));
		return nullptr;
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create binding. Missing View.")));
		return nullptr;
	}

	UMVVMBlueprintViewEvent* Event = MVVMEditorSubsystem->AddEvent(WidgetBlueprint);
	if (!IsValid(Event))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to add event binding to widget blueprint.")));
		return nullptr;
	}

	Event->SetEventPath(EventPath);
	Event->SetDestinationPath(DestinationPath);
	return Event;
}

TArray<FString> UMVVMToolset::ListWidgetViewEvents(UWidgetBlueprint* WidgetBlueprint)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get available view events for null widget")));
		return TArray<FString>();
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get available view events for widget %s. UMVVMEditorSubsystem not loaded."), *WidgetBlueprint->GetName()));
		return TArray<FString>();
	}

	if (!IsValid(WidgetBlueprint->WidgetTree))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get available view events for invalid widget.")));
		return TArray<FString>();
	}

	TArray<FString> OutEventProperties;

	{
		const UClass* RootClass = WidgetBlueprint->GeneratedClass ? WidgetBlueprint->GeneratedClass : WidgetBlueprint->SkeletonGeneratedClass;
		TArray<const FProperty*> Chain;
		TArray<TArray<const FProperty*>> AllChains;
		BuildPropertyChains_Recursive(RootClass, Chain, AllChains);

		for (const TArray<const FProperty*>& WidgetChain : AllChains)
		{
			FMVVMBlueprintPropertyPath BlueprintPropertyPath;
			BlueprintPropertyPath.SetSelfContext();
			for (const FProperty* Prop : WidgetChain)
			{
				BlueprintPropertyPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(Prop));
			}
			if (UMVVMBlueprintViewEvent::Supports(WidgetBlueprint, BlueprintPropertyPath))
			{
				OutEventProperties.Add(BlueprintPropertyPath.ToString(WidgetBlueprint, false, false));
			}
		}
	}

	WidgetBlueprint->WidgetTree->ForEachWidget([WidgetBlueprint, &OutEventProperties](UWidget* Widget)
	{
		if (!Widget)
		{
			return;
		}

		TArray<const FProperty*> Chain;
		TArray<TArray<const FProperty*>> AllChains;
		BuildPropertyChains_Recursive(Widget->GetClass(), Chain, AllChains);

		for (const TArray<const FProperty*>& WidgetChain : AllChains)
		{
			FMVVMBlueprintPropertyPath BlueprintPropertyPath;
			BlueprintPropertyPath.SetWidgetName(Widget->GetFName());
			for (const FProperty* Prop : WidgetChain)
			{
				BlueprintPropertyPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(Prop));
			}
			if (UMVVMBlueprintViewEvent::Supports(WidgetBlueprint, BlueprintPropertyPath))
			{
				OutEventProperties.Add(BlueprintPropertyPath.ToString(WidgetBlueprint, false, false));
			}
		}
	});


	// Add view model events
	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set list ViewModels used by widget '%s'. Invalid MVVM View."), *GetPathNameSafe(WidgetBlueprint)));
		return TArray<FString>();

	}

	TArray<UClass*> Results;
	for(const FMVVMBlueprintViewModelContext& ViewModelContext : View->GetViewModels())
	{
		
		if (UClass* Class = ViewModelContext.GetViewModelClass())
		{
			TArray<const FProperty*> Chain;
			TArray<TArray<const FProperty*>> AllChains;
			BuildPropertyChains_Recursive(Class, Chain, AllChains);

			for (const TArray<const FProperty*>& WidgetChain : AllChains)
			{
				FMVVMBlueprintPropertyPath BlueprintPropertyPath;
				BlueprintPropertyPath.SetViewModelId(ViewModelContext.GetViewModelId());
				for (const FProperty* Prop : WidgetChain)
				{
					BlueprintPropertyPath.AppendPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(Prop));
				}
				if (UMVVMBlueprintViewEvent::Supports(WidgetBlueprint, BlueprintPropertyPath))
				{
					OutEventProperties.Add(BlueprintPropertyPath.ToString(WidgetBlueprint, false, false));
				}
			}
		}
	}

	return OutEventProperties;
}