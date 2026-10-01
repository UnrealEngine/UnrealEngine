// Copyright Epic Games, Inc. All Rights Reserved.

#include "MVVMToolset/MVVMToolset.h"

#include "AssetRegistry/AssetRegistryHelpers.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BlueprintEditorLibrary.h"
#include "Bindings/MVVMBindingHelper.h"
#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Blueprint/BlueprintSupport.h"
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
#include "MVVMSubsystem.h"
#include "MVVMViewModelBase.h"
#include "MVVMWidgetBlueprintExtension_View.h"
#include "Types/MVVMAvailableBinding.h"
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

TArray<FName> UMVVMToolset::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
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

	if (!UToolsetLibrary::ValidateAssetPath(PackagePath))
	{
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
	// Callers may include a trailing slash (e.g. "/Game/UI/"), but package paths on the asset registry
	// and on UClass packages never do, so normalize it away before comparing.
	FString NormalizedSearchPath = SearchPath;
	NormalizedSearchPath.RemoveFromEnd(TEXT("/"));

	auto MatchesSearchPath = [&NormalizedSearchPath](const UClass* Class) -> bool
	{
		if (Class == nullptr)
		{
			return false;
		}
		if (NormalizedSearchPath.IsEmpty())
		{
			return true;
		}
		const FString PackagePath = FPackageName::GetLongPackagePath(Class->GetPackage()->GetName());
		return PackagePath == NormalizedSearchPath || PackagePath.StartsWith(NormalizedSearchPath + TEXT("/"));
	};

	// GetDerivedClasses walks the in-memory class hierarchy and has no filter option, so
	// we need to filter its results by the search path ourselves
	TArray<UClass*> Results;
	{
		TArray<UClass*> LoadedClasses;
		GetDerivedClasses(UMVVMViewModelBase::StaticClass(), LoadedClasses, true);
		for (UClass* Class : LoadedClasses)
		{
			if (MatchesSearchPath(Class))
			{
				Results.Add(Class);
			}
		}
	}

	FARFilter Filter;
	Filter.ClassPaths.Add(UMVVMViewModelBase::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	if (!NormalizedSearchPath.IsEmpty())
	{
		Filter.PackagePaths.Add(FName(*NormalizedSearchPath));
		Filter.bRecursivePaths = true;
	}

	TArray<FAssetData> AssetList;
	UAssetRegistryHelpers::GetBlueprintAssets(Filter, AssetList);
	for (const FAssetData& AssetData : AssetList)
	{
		// We resolve each asset's generated class (the actual ViewModel class) rather than the UBlueprint wrapper that
		// FAssetData::GetClass() would return.
		FString GeneratedClassPath;
		if (AssetData.GetTagValue(FBlueprintTags::GeneratedClassPath, GeneratedClassPath))
		{
			const FString ClassObjectPath = FPackageName::ExportTextPathToObjectPath(GeneratedClassPath);
			if (UClass* GeneratedClass = LoadClass<UMVVMViewModelBase>(nullptr, *ClassObjectPath))
			{
				Results.AddUnique(GeneratedClass);
			}
		}
	}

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

namespace
{
	// Fills one direction of a binding's conversion (function name + input-pin sources).
	// When bSourceToDestination is true this extracts the forward (source -> destination)
	// conversion; otherwise the backward (destination -> source) conversion, covering TwoWay and
	// OneWayToSource bindings. Returns true when a conversion function is present for that
	// direction, in which case the matching direct property path (SourcePath / DestinationPath) is
	// emptied and the real inputs live on the conversion function's argument pins. Mirrors the
	// per-direction extraction in UE::MVVM::Private::GetBindingPathName so a multi-argument
	// conversion is represented correctly.
	bool PopulateBindingConversion(const UWidgetBlueprint* WidgetBlueprint, const FMVVMBlueprintViewBinding& Binding, bool bSourceToDestination, FMVVMViewBindingConversion& OutConversion)
	{
		const UMVVMBlueprintViewConversionFunction* ConversionFunction = Binding.Conversion.GetConversionFunction(bSourceToDestination);
		if (!ConversionFunction)
		{
			return false;
		}

		// An unresolved function reference (e.g. a Node whose class is gone) has no name. Report it the
		// same way GetBindingPathName does instead of the "None" string of an empty FName.
		const FName FunctionName = ConversionFunction->GetConversionFunction().GetName();
		OutConversion.FunctionName = FunctionName.IsNone() ? TEXT("<ERROR>") : FunctionName.ToString();
		for (const FMVVMBlueprintPin& Pin : ConversionFunction->GetPins())
		{
			// A split struct pin carries no value of its own; its inputs are the sub-pins that follow it.
			if (Pin.IsSplit())
			{
				continue;
			}

			FMVVMViewBindingSource& Source = OutConversion.Sources.Emplace_GetRef();
			Source.ArgumentName = Pin.GetId().ToString();
			if (Pin.UsedPathAsValue())
			{
				Source.Path = Pin.GetPath().ToString(WidgetBlueprint, false, false);
			}
			else
			{
				// Unbound pin: report its literal default value instead of a property path.
				Source.Path = Pin.GetValueAsString(WidgetBlueprint->SkeletonGeneratedClass);
				Source.bIsLiteralValue = true;
			}
		}
		return true;
	}
}

TArray<FMVVMViewBindingDescription> UMVVMToolset::ListWidgetViewBindings(UWidgetBlueprint* WidgetBlueprint)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to list view bindings. Invalid widget blueprint."));
		return TArray<FMVVMViewBindingDescription>();
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to get View for widget '%s'."), *WidgetBlueprint->GetPathName()));
		return TArray<FMVVMViewBindingDescription>();
	}

	TArray<FMVVMViewBindingDescription> Results;
	for (const FMVVMBlueprintViewBinding& Binding : View->GetBindings())
	{
		FMVVMViewBindingDescription& Description = Results.Emplace_GetRef();
		Description.BindingId = Binding.BindingId;
		Description.DisplayName = Binding.GetDisplayNameString(WidgetBlueprint, true);
		Description.BindingType = Binding.BindingType;
		Description.bEnabled = Binding.bEnabled;
		Description.bCompile = Binding.bCompile;

		// Source (forward) endpoint: a source-to-destination conversion, or a direct property path.
		if (!PopulateBindingConversion(WidgetBlueprint, Binding, /*bSourceToDestination*/true, Description.SourceToDestinationConversion)
			&& Binding.SourcePath.IsValid())
		{
			Description.SourcePath = Binding.SourcePath.ToString(WidgetBlueprint, false, false);
		}

		// Destination (backward) endpoint: a destination-to-source conversion, or a direct property path.
		if (!PopulateBindingConversion(WidgetBlueprint, Binding, /*bSourceToDestination*/false, Description.DestinationToSourceConversion)
			&& Binding.DestinationPath.IsValid())
		{
			Description.DestinationPath = Binding.DestinationPath.ToString(WidgetBlueprint, false, false);
		}
	}

	return Results;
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

bool UMVVMToolset::SetBindingMode(UWidgetBlueprint* WidgetBlueprint, const FGuid& BindingID, EMVVMBindingMode Mode)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to set binding mode. Invalid widget blueprint."));
		return false;
	}

	if (GEditor->IsPlayingSessionInEditor())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SetBindingMode: Not supported during PIE."));
		return false;
	}

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set binding mode. UMVVMEditorSubsystem not loaded.")));
		return false;
	}

	UMVVMBlueprintView* View = GetWidgetView(WidgetBlueprint);
	if (!IsValid(View))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set binding mode. Invalid MVVM View")));
		return false;
	}

	FMVVMBlueprintViewBinding* Binding = View->GetBinding(BindingID);
	if (Binding == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to set binding mode. Invalid BindingId '%s'."), *BindingID.ToString()));
		return false;
	}

	MVVMEditorSubsystem->SetBindingTypeForBinding(WidgetBlueprint, *Binding, Mode);
	return true;
}

TArray<FString> UMVVMToolset::ListBindableWidgetProperties(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget)
{
	if (!IsValid(WidgetBlueprint))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to list bindable widget properties. Invalid widget blueprint."));
		return TArray<FString>();
	}

	if (!IsValid(Widget))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Failed to list bindable widget properties. Invalid widget."));
		return TArray<FString>();
	}

	// Mirror the Accessor fallback used elsewhere in this file (e.g. ListWidgetViewEvents):
	// freshly created/uncompiled blueprints may not have a GeneratedClass yet.
	const UClass* AccessorClass = WidgetBlueprint->GeneratedClass ? WidgetBlueprint->GeneratedClass : WidgetBlueprint->SkeletonGeneratedClass;

	TArray<FString> Results;
	const TArray<FMVVMAvailableBinding> Bindings = UMVVMSubsystem::GetAvailableBindings(Widget->GetClass(), AccessorClass);
	Results.Reserve(Bindings.Num());
	for (const FMVVMAvailableBinding& Binding : Bindings)
	{
		Results.Add(Binding.GetBindingName().ToString());
	}
	return Results;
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

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create binding. UMVVMEditorSubsystem not loaded.")));
		return FGuid();
	}

	const FMVVMBlueprintPropertyPath SourcePath = MVVMEditorSubsystem->ResolvePropertyPath(WidgetBlueprint, SourceContext, SourcePropertyPath, Error);
	if(!SourcePath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. Invalid SourcePropertyPath. Reason: %s"), *Error));
		return FGuid();
	}

	const FMVVMBlueprintPropertyPath DestinationPath = MVVMEditorSubsystem->ResolvePropertyPath(WidgetBlueprint, DestinationContext, DestinationPropertyPath, Error);
	if(!DestinationPath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. Invalid DestinationPropertyPath. Reason: %s"), *Error));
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

	MVVMEditorSubsystem->TryAutoConvertBinding(WidgetBlueprint, NewBinding, ConversionName);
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
		UE_LOGF(LogTemp, Warning, "SetWidgetViewConfig on '%ls': bInitializeBindingsOnConstruct forced to false because bInitializeSourcesOnConstruct is false.", *WidgetBlueprint->GetPathName());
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

	UMVVMEditorSubsystem* MVVMEditorSubsystem = GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>();
	if (!IsValid(MVVMEditorSubsystem))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create binding. UMVVMEditorSubsystem not loaded.")));
		return nullptr;
	}

	FString Error;
	const FMVVMBlueprintPropertyPath EventPath = MVVMEditorSubsystem->ResolvePropertyPath(WidgetBlueprint, EventContext, EventPropertyPath, Error);
	if(!EventPath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. %s"), *Error));
		return nullptr;
	}

	const FMVVMBlueprintPropertyPath DestinationPath = MVVMEditorSubsystem->ResolvePropertyPath(WidgetBlueprint, DestinationContext, DestinationPropertyPath, Error);
	if(!DestinationPath.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create view binding. %s"), *Error));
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