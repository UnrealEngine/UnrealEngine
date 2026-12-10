// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "View/MVVMViewClass.h"
#include "Types/MVVMFieldContext.h"
#include "View/MVVMView.h"
#include "View/MVVMViewModelContextResolver.h"
#include "Modules/ModuleManager.h"
#include "ModelViewViewModelModule.h"

#include "Bindings/MVVMFieldPathHelper.h"
#include "Blueprint/UserWidget.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Extensions/ContextDataWidgetExtension.h"
#include "MVVMGameSubsystem.h"
#include "MVVMMessageLog.h"
#include "MVVMSubsystem.h"

#include <limits>

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "View/MVVMViewModelKeeper.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MVVMViewClass)


#define LOCTEXT_NAMESPACE "MVVMViewClass"

namespace UE::MVVM::Private
{
UMVVMViewModelBase* GetGlobalCollectionViewModel(UUserWidget* InUserWidget, const FMVVMViewModelContext& GlobalViewModelInstance, UMVVMViewModelCollectionObject*& Collection)
{
	Collection = nullptr;
	UMVVMViewModelBase* FoundViewModelInstance = nullptr;
	if (GlobalViewModelInstance.IsValid())
	{
		if (const UWorld* World = InUserWidget->GetWorld())
		{
			if (const UGameInstance* GameInstance = World->GetGameInstance())
			{
				// The subsystem is null before the game instance is initialized and after it has shut down.
				const UMVVMGameSubsystem* GameSubsystem = GameInstance->GetSubsystem<UMVVMGameSubsystem>();
				Collection = GameSubsystem ? GameSubsystem->GetViewModelCollection() : nullptr;
				if (Collection)
				{
					FoundViewModelInstance = Collection->FindViewModelInstance(GlobalViewModelInstance);
				}
			}
		}
	}

	if (FoundViewModelInstance != nullptr)
	{
		ensureMsgf(FoundViewModelInstance->IsA(GlobalViewModelInstance.ContextClass), TEXT("The Global View Model Instance is not of the expected type."));
	}
	return FoundViewModelInstance;
}
} // namespace

///////////////////////////////////////////////////////////////////////
// 
///////////////////////////////////////////////////////////////////////
UObject* FMVVMViewClass_Source::GetOrCreateInstance(const UMVVMViewClass* InViewClass, UMVVMView* InView, UUserWidget* InUserWidget) const
{
	check(InViewClass);
	check(InView);
	check(InUserWidget);

	UObject* Result = nullptr;
	const bool bOptional = IsOptional();
	// Design-time (designer-canvas preview): creation modes that need game state (resolver,
	// global collection, context reference) skip quietly, and unresolved paths must not spam
	// the message log - the preview rebuilds on every property edit. Folds away in cooked builds.
	const bool bDesignTime = InUserWidget->IsDesignTime();

	auto GetInstanceObjectFromProperty = [&]() -> bool
	{
		TValueOrError<UE::MVVM::FFieldContext, void> FieldPathResult = InViewClass->GetBindingLibrary().EvaluateFieldPath(InUserWidget, FieldPath);
		if (FieldPathResult.HasValue())
		{
			TValueOrError<UObject*, void> ObjectResult = UE::MVVM::FieldPathHelper::EvaluateObjectProperty(FieldPathResult.GetValue());
			if (ObjectResult.HasValue() && ObjectResult.GetValue() != nullptr)
			{
				Result = ObjectResult.GetValue();
			}
		}

		return Result != nullptr || bOptional;
	};

	if ((Flags & (uint16)EFlags::TypeCreateInstance) != 0)
	{
		if (ExpectedSourceType.Get() != nullptr)
		{
#if WITH_EDITOR
			// The view this view replaces created an instance that stays in use, also an exposed one whose widget property a rebuild cleared.
			if (UE::MVVM::Private::ViewModelKeeper)
			{
				UE::MVVM::Private::ViewModelKeeper->TakeViewModel(*InView, *this, false, Result);
			}
#endif
			// We fetch the instance that was exposed through the editor if it exists, otherwise we create a fresh one.
			if (!Result && (Flags & (uint16)EFlags::IsViewModelInstanceExposed) != 0)
			{
				if (ensure(FieldPath.IsValid()))
				{
					if (!GetInstanceObjectFromProperty() && !bDesignTime)
					{
						UE::MVVM::FMessageLog Log(InUserWidget);
						Log.Error(FText::Format(LOCTEXT("CreateInstanceInvalidStaticInstance", "The source '{0}' was not found for the static view model at initialization."), FText::FromName(PropertyName)));
					}
#if WITH_EDITOR
					// Only a Blueprint reinstance in the editor can leave the exposed instance on a stale class.
					else if (Result && !Result->IsA(ExpectedSourceType.Get()))
					{
						UObject* PreviousInstance = Result;
						EObjectFlags ReplacementFlags = RF_Transient;
						if (PreviousInstance->HasAnyFlags(RF_Transactional))
						{
							ReplacementFlags |= RF_Transactional;
						}

						Result = NewObject<UObject>(InUserWidget, ExpectedSourceType.Get(), NAME_None, ReplacementFlags);
						UEngine::FCopyPropertiesForUnrelatedObjectsParams CopyParams;
						// The stale instance may match its old CDO, but those values still need to be copied
						// to the replacement class.
						CopyParams.bDoDelta = false;
						UEngine::CopyPropertiesForUnrelatedObjects(PreviousInstance, Result, CopyParams);

						// The user widget property is updated to Result by InitializeSourceInternal. Move the stale
						// instance out of the widget's ownership hierarchy while existing references remain GC-safe.
						const bool bRenamed = PreviousInstance->Rename(
							nullptr,
							GetTransientPackage(),
							REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
						ensure(bRenamed);
					}
#endif
				}
			}
			else if (!Result)
			{
				Result = NewObject<UObject>(InUserWidget, ExpectedSourceType.Get(), NAME_None, RF_Transient);
			}
		}
		else if (!bOptional)
		{
			UE::MVVM::FMessageLog Log(InUserWidget);
			Log.Error(FText::Format(LOCTEXT("CreateInstanceCreateInstance", "The source '{0}' could not be created. The class is not loaded."), FText::FromName(PropertyName)));
		}
	}
	else if (IsContextReference())
	{
		if (bDesignTime)
		{
			return nullptr;
		}

		UE::MVVM::FMessageLog Log(InUserWidget);

		if (ExpectedSourceType.Get() != nullptr)
		{
			const FContextSourceInfo ContextSourceInfo = GetContextSourceInfo(InUserWidget);
			if (ContextSourceInfo.View)
			{
				Result = ContextSourceInfo.Source;

				Log.Info(FText::Format(LOCTEXT("CreateInstanceContextUserWidgetFound", "The source '{0}' was found on view from user widget '{1}'"), FText::FromName(PropertyName), FText::FromString(GetNameSafe(ContextSourceInfo.UserWidget))));
			}
			else if (ContextSourceInfo.Source)
			{
				Result = ContextSourceInfo.Source;

				Log.Info(FText::Format(LOCTEXT("CreateInstanceContextDataFound", "The source '{0}' was found on context data from widget '{1}'"), FText::FromName(PropertyName), FText::FromString(GetNameSafe(ContextSourceInfo.UserWidget))));
			}
			else
			{
				Log.Error(FText::Format(LOCTEXT("CreateInstanceContextUserWidgetMissing", "The source '{0}' could not be created. No user widget found that provides an instance of '{1}'"), FText::FromName(PropertyName), FText::FromString(GetNameSafe(ExpectedSourceType))));
			}		
		}
		else if (!bOptional)
		{
			Log.Error(FText::Format(LOCTEXT("CreateInstanceContextClassMissing", "The source '{0}' could not be created. The class is not loaded."), FText::FromName(PropertyName)));
		}
	}
	else if (IsUserWidget())
	{ 
		Result = InUserWidget;
	}
	else if (Resolver)
	{
		if (bDesignTime)
		{
			return nullptr;
		}

		Result = Resolver->CreateInstance(ExpectedSourceType.Get(), InUserWidget, InView);
		if (!Result && !bOptional)
		{
			UE::MVVM::FMessageLog Log(InUserWidget);
			Log.Error(FText::Format(LOCTEXT("CreateInstanceFailResolver", "The source '{0}' could not be created. Resolver returned an invalid value."), FText::FromName(PropertyName)));
		}
		if (Result && !Result->IsA(ExpectedSourceType.Get()))
		{
			Result = nullptr;

			UE::MVVM::FMessageLog Log(InUserWidget);
			Log.Error(FText::Format(LOCTEXT("CreateInstanceFailResolverExpected", "The source '{0}' could not be created. Resolver returned viewodel of an unexpected type."), FText::FromName(PropertyName)));
		}
	}
	else if (GlobalViewModelInstance.IsValid())
	{
		if (bDesignTime)
		{
			return nullptr;
		}

		UMVVMViewModelCollectionObject* Collection = nullptr;
		UMVVMViewModelBase* FoundViewModelInstance = UE::MVVM::Private::GetGlobalCollectionViewModel(InUserWidget, GlobalViewModelInstance, Collection);

		if (FoundViewModelInstance != nullptr)
		{
			ensureMsgf(FoundViewModelInstance->IsA(GlobalViewModelInstance.ContextClass), TEXT("The Global View Model Instance is not of the expected type."));
			Result = FoundViewModelInstance;
		}
		else if (!bOptional)
		{
			UE::MVVM::FMessageLog Log(InUserWidget);
			if (Collection)
			{
				Log.Error(FText::Format(LOCTEXT("CreateInstanceFailedGlobal", "The source '{0}' was not found in the global view model collection."), FText::FromName(GlobalViewModelInstance.ContextName)));
			}
			else
			{
				Log.Error(FText::Format(LOCTEXT("CreateInstanceFailedGlobalInstance", "The source '{0}' will be invalid because the global view model collection could not be found."), FText::FromName(GlobalViewModelInstance.ContextName)));
			}
		}
	}
	else if (FieldPath.IsValid())
	{
		if (!GetInstanceObjectFromProperty() && !bDesignTime)
		{
			UE::MVVM::FMessageLog Log(InUserWidget);
			Log.Error(FText::Format(LOCTEXT("CreateInstanceInvalidBinding", "The source '{0}' was evaluated to be invalid at initialization."), FText::FromName(PropertyName)));
		}
	}

	return Result;
}

void FMVVMViewClass_Source::ReleaseInstance(UObject* ViewModel, const UMVVMView* View) const
{
	if (Resolver)
	{
		Resolver->DestroyInstance(ViewModel, View);
	}
}

TScriptInterface<INotifyFieldValueChanged> FMVVMViewClass_Source::GetGlobalCollectionViewModel(UUserWidget* InUserWidget) const
{
	UMVVMViewModelCollectionObject* Collection = nullptr;
	UMVVMViewModelBase* FoundViewModelInstance = UE::MVVM::Private::GetGlobalCollectionViewModel(InUserWidget, GlobalViewModelInstance, Collection);
	return FoundViewModelInstance ? TScriptInterface<INotifyFieldValueChanged>(FoundViewModelInstance) : TScriptInterface<INotifyFieldValueChanged>();
}

FMVVMViewClass_Source::FContextSourceInfo FMVVMViewClass_Source::GetContextSourceInfo(UUserWidget* UserWidget) const
{
	TSet<const UUserWidget*, DefaultKeyFuncs<const UUserWidget*>, TInlineSetAllocator<64>> WidgetsToSearch;
	WidgetsToSearch.Add(UserWidget);

	for (int32 Index = 0; Index < WidgetsToSearch.Num(); ++Index)
	{
		const UUserWidget* ContextWidget = WidgetsToSearch[FSetElementId::FromInteger(Index)];

		if (!ensure(ContextWidget))
		{
			continue;
		}

		// Add outers to the search list first (depth first search)
		for (const UUserWidget* OuterWidget = ContextWidget->GetTypedOuter<UUserWidget>(); OuterWidget; OuterWidget = OuterWidget->GetTypedOuter<UUserWidget>())
		{
			WidgetsToSearch.Add(OuterWidget);
		}

		// Check if there's a data extension that would provide this binding
		if (const UContextDataWidgetExtension* ContextDataExtension = ContextWidget->GetExtension<UContextDataWidgetExtension>())
		{
			if (UObject* ContextData = ContextDataExtension->FindData(ExpectedSourceType))
			{
				FContextSourceInfo Result;
				Result.UserWidget = const_cast<UUserWidget*>(ContextWidget);
				Result.Source = ContextData;
				return Result;
			}

			if (const UUserWidget* ExtensionContextWidget = ContextDataExtension->GetContextWidget())
			{
				WidgetsToSearch.Add(ExtensionContextWidget);
			}
		}

		// A widget has one view per WidgetBlueprint class layer that compiled bindings, so a source
		// can live on any of the views attached to the widget. Inherited viewmodel stubs resolve
		// against the sibling view that owns the creation logic (see the bIsInherited block in
		// FMVVMViewBlueprintCompiler::CompileSources). Checking every view also covers outer widgets
		// that are themselves inherited pairs. The self exclusion in the predicate only matters on
		// the originating widget, where this source's own view is part of the search.
		TArray<UUserWidgetExtension*> AllViews = ContextWidget->GetExtensions(UMVVMView::StaticClass());
		auto MakeResult = [ContextWidget](UMVVMView* InView, int32 InFoundIndex)
		{
			FContextSourceInfo Result;
			Result.View = InView;
			Result.SourceKey = InFoundIndex;
			Result.UserWidget = const_cast<UUserWidget*>(ContextWidget);
			Result.Source = InView->GetSource(Result.SourceKey).Source;
			return Result;
		};

		UMVVMView* FallbackView = nullptr;
		int32 FallbackIndex = INDEX_NONE;
		for (UUserWidgetExtension* Extension : AllViews)
		{
			UMVVMView* View = CastChecked<UMVVMView>(Extension);
			if (View->GetViewClass())
			{
				const int32 FoundIndex = View->GetViewClass()->GetSources().IndexOfByPredicate(
					[this](const FMVVMViewClass_Source& Other)
					{
						// The source class can be null when the class is not loaded (see GetOrCreateInstance).
						const UClass* OtherSourceClass = Other.GetSourceClass();
						return &Other != this
							&& Other.IsViewModel()
							&& OtherSourceClass != nullptr
							&& OtherSourceClass->IsChildOf(ExpectedSourceType)
							&& (GetName().IsNone() ? Other.GetName().IsNone() : GetName() == Other.GetName());
					});
				if (View->GetSources().IsValidIndex(FoundIndex))
				{
					// Prefer the source that owns the creation logic. Another context reference
					// stub can match here too (multi level inheritance); only settle for a stub
					// when no view on this widget has the creator source.
					if (!View->GetViewClass()->GetSources()[FoundIndex].IsContextReference())
					{
						return MakeResult(View, FoundIndex);
					}
					if (FallbackIndex == INDEX_NONE)
					{
						FallbackView = View;
						FallbackIndex = FoundIndex;
					}
				}
			}
		}
		if (FallbackIndex != INDEX_NONE)
		{
			return MakeResult(FallbackView, FallbackIndex);
		}
	}

	return FContextSourceInfo();
}

#if UE_WITH_MVVM_DEBUGGING
FMVVMViewClass_Source::FToStringArgs FMVVMViewClass_Source::FToStringArgs::Short()
{
	FToStringArgs Result;
	Result.bUseDisplayName = false;
	Result.bAddCreationMode = false;
	Result.bAddFlags = false;
	return Result;
}

FMVVMViewClass_Source::FToStringArgs FMVVMViewClass_Source::FToStringArgs::All()
{
	return FToStringArgs();
}

FString FMVVMViewClass_Source::ToString(const UMVVMViewClass* ViewClass, FToStringArgs Args) const
{
	check(ViewClass);

	TStringBuilder<512> StringBuilder;
	StringBuilder << TEXT("Type: ");
#if WITH_EDITOR
	if (Args.bUseDisplayName)
	{
		StringBuilder << ExpectedSourceType->GetDisplayNameText().ToString();
	}
	else
#endif
	{
		StringBuilder << ExpectedSourceType->GetPathName();
	}
	
	StringBuilder << TEXT(", SourceName: ");
	StringBuilder << GetName();

	bool bHasFlag = false;
	auto AddPipe = [&StringBuilder, &bHasFlag]()
		{
			if (bHasFlag)
			{
				StringBuilder << TEXT('|');
			}
			bHasFlag = true;
		};

	if (Args.bAddFields)
	{
		StringBuilder << TEXT("\n    FieldIds: ");
		bHasFlag = false;
		for (const FMVVMViewClass_FieldId& FieldId : GetFieldIds())
		{
			AddPipe();
			StringBuilder << FieldId.GetName();
		}
	}

	if (Args.bAddBindings)
	{
		StringBuilder << TEXT("\n    Bindings: ");
		bHasFlag = false;
		for (const FMVVMViewClass_SourceBinding& SourceBinding : GetBindings())
		{
			StringBuilder << TEXT("\n        FieldId: ");
			StringBuilder << SourceBinding.GetFieldId().GetFieldName();
			StringBuilder << TEXT(" BindingIndex: ");
			StringBuilder << SourceBinding.GetBindingKey().GetIndex();
			StringBuilder << TEXT(" Flags: ");
			if (SourceBinding.ExecuteAtInitialization())
			{
				StringBuilder << TEXT("ExecuteAtInit ");
			}
		}
	}

	if (Args.bAddFlags)
	{
		StringBuilder << TEXT("\n    Flags: ");
		bHasFlag = false;
		if (IsUserWidget())
		{
			AddPipe();
			StringBuilder << TEXT("UserWidget");
		}
		if (IsUserWidgetProperty())
		{
			AddPipe();
			StringBuilder << TEXT("Property");
		}
		if (RequireSettingUserWidgetProperty())
		{
			AddPipe();
			StringBuilder << TEXT("SetProperty");
		}
		if (CanBeSet())
		{
			AddPipe();
			StringBuilder << TEXT("CanBeSet");
		}
		if (CanBeEvaluated())
		{
			AddPipe();
			StringBuilder << TEXT("CanBeEvaluated");
		}
		if (HasEvaluateBindings())
		{
			AddPipe();
			StringBuilder << TEXT("HasEvaluateBindings");
		}
		if (IsOptional())
		{
			AddPipe();
			StringBuilder << TEXT("Optional");
		}
		if (HasTickBindings())
		{
			AddPipe();
			StringBuilder << TEXT("HasTickBindings");
		}
		if (IsViewModel())
		{
			AddPipe();
			StringBuilder << TEXT("IsViewModel");
		}
		if ((Flags & (uint16)EFlags::IsViewModelInstanceExposed) != 0)
		{
			AddPipe();
			StringBuilder << TEXT("EditDefaultOnly");
		}
		if (RequireGlobalViewModelCollectionUpdate())
		{
			AddPipe();
			StringBuilder << TEXT("GlobalCollectionAutoUpdate");
		}
		if (AlwaysExecuteBindingsOnSetSource())
		{
			AddPipe();
			StringBuilder << TEXT("AlwaysExecuteBindingsOnSetSource");
		}
	}

	if (Args.bAddCreationMode)
	{
		StringBuilder << TEXT("\n    CreationType: ");
		if ((Flags & (uint16)EFlags::TypeCreateInstance) != 0)
		{
			StringBuilder << TEXT("CreateInstance");
			if ((Flags & (uint16)EFlags::IsViewModelInstanceExposed) != 0)
			{
				StringBuilder << TEXT(", InstanceExposed");
			}
		}
		else if (Resolver)
		{
			StringBuilder << Resolver->GetClass()->GetFullName();
		}
		else if (GlobalViewModelInstance.IsValid())
		{
			StringBuilder << TEXT("GlobalCollection={");
			if (GlobalViewModelInstance.ContextClass)
			{
				StringBuilder << GlobalViewModelInstance.ContextClass->GetPathName();
			}
			else
			{
				StringBuilder << TEXT("<Invalid>");
			}
			StringBuilder << TEXT(", ");
			StringBuilder << GlobalViewModelInstance.ContextName;
			StringBuilder << TEXT("}");
		}
		else if (FieldPath.IsValid())
		{
			StringBuilder << TEXT("Path=");
			TValueOrError<FString, FString> FieldPathString = ViewClass->GetBindingLibrary().FieldPathToString(FieldPath, Args.bUseDisplayName);
			if (FieldPathString.HasValue())
			{
				StringBuilder << FieldPathString.GetValue();
			}
			else
			{
				StringBuilder << TEXT("<Error>");
				StringBuilder << FieldPathString.GetError();
			}
		}
		else
		{
			StringBuilder << TEXT("None"); // The setting is Manual. At runtime, do nothing.
		}
	}

	return StringBuilder.ToString();
}
#endif

///////////////////////////////////////////////////////////////////////
// 
///////////////////////////////////////////////////////////////////////
namespace UE::MVVM::Private
{
	FAutoConsoleVariable CVarDefaultEvaluationMode(
		TEXT("MVVM.DefaultExecutionMode"),
		static_cast<uint8>(EMVVMExecutionMode::DelayedWhenSharedElseImmediate),
		TEXT("The default evaluation mode of a MVVM binding. Must restart if changed."),
		EConsoleVariableFlags::ECVF_ReadOnly
	);
}

EMVVMExecutionMode FMVVMViewClass_Binding::GetExecuteMode() const
{
	struct FLocal
	{
		FLocal()
		{
			IConsoleVariable* CVarDefaultExecutionMode = IConsoleManager::Get().FindConsoleVariable(TEXT("MVVM.DefaultExecutionMode"));
			if (ensure(CVarDefaultExecutionMode))
			{
				DefaultMode = (EMVVMExecutionMode)CVarDefaultExecutionMode->GetInt();
			}
		}
		EMVVMExecutionMode DefaultMode = EMVVMExecutionMode::DelayedWhenSharedElseImmediate;
	};
	static FLocal Local;

	EMVVMExecutionMode Result = (Flags & (uint8)EFlags::OverrideExecuteMode) == 0 ? Local.DefaultMode : ExecutionMode;
	return Result == EMVVMExecutionMode::DelayedWhenSharedElseImmediate ? (IsShared() ? EMVVMExecutionMode::Delayed : EMVVMExecutionMode::Immediate) : Result;
}

#if UE_WITH_MVVM_DEBUGGING
FMVVMViewClass_Binding::FToStringArgs FMVVMViewClass_Binding::FToStringArgs::Short()
{
	FToStringArgs Result;
	Result.bUseDisplayName = false;
	Result.bAddFlags = false;
	Result.bAddBindingId = false;
	Result.bAddBindingFields = true;
	Result.bAddSources = false;
	return Result;
}

FMVVMViewClass_Binding::FToStringArgs FMVVMViewClass_Binding::FToStringArgs::All()
{
	return FToStringArgs();
}

FString FMVVMViewClass_Binding::ToString(const UMVVMViewClass* ViewClass, FToStringArgs Args) const
{
	TStringBuilder<1024> StringBuilder;

	bool bAddNewLine = false;
	auto AddNewLine = [&StringBuilder, &bAddNewLine]()
		{
			if (bAddNewLine)
			{
				StringBuilder << TEXT("\n    ");
			}
			bAddNewLine = true;
		};

#if WITH_EDITOR
	if (Args.bAddBindingId)
	{
		AddNewLine();
		StringBuilder << TEXT("BindingId: ");
		EditorId.AppendString(StringBuilder);
	}
#endif

	if (Args.bAddBindingFields)
	{
		if (GetBinding().IsValid())
		{
			AddNewLine();
			StringBuilder << TEXT("Binding: ");

			FString SourceString;
			FString DestinationString;
			FString ConversionString;
			bool bErrorStrings = false;
			if (GetBinding().GetSourceFieldPath().IsValid())
			{
				TValueOrError<FString, FString> SourceFieldPathString = ViewClass->GetBindingLibrary().FieldPathToString(GetBinding().GetSourceFieldPath(), Args.bUseDisplayName);
				SourceString = SourceFieldPathString.HasValue() ? SourceFieldPathString.StealValue() : SourceFieldPathString.StealError();
				bErrorStrings = bErrorStrings || SourceFieldPathString.HasError();
			}
			{
				TValueOrError<FString, FString> DestinationFieldPathString = ViewClass->GetBindingLibrary().FieldPathToString(GetBinding().GetDestinationFieldPath(), Args.bUseDisplayName);
				DestinationString = DestinationFieldPathString.HasValue() ? DestinationFieldPathString.StealValue() : DestinationFieldPathString.StealError();
				bErrorStrings = bErrorStrings || DestinationFieldPathString.HasError();
			}
			if (GetBinding().GetConversionFunctionFieldPath().IsValid())
			{
				TValueOrError<FString, FString> ConversionFieldPathString = ViewClass->GetBindingLibrary().FieldPathToString(GetBinding().GetConversionFunctionFieldPath(), Args.bUseDisplayName);
				ConversionString = ConversionFieldPathString.HasValue() ? ConversionFieldPathString.StealValue() : ConversionFieldPathString.StealError();
				bErrorStrings = bErrorStrings || ConversionFieldPathString.HasError();
			}

			if (bErrorStrings)
			{
				StringBuilder << TEXT("Error: ");
			}

			if (Args.bUseDisplayName)
			{
				StringBuilder << TEXT('"');
			}
			StringBuilder << DestinationString;
			if (Args.bUseDisplayName)
			{
				StringBuilder << TEXT('"');
			}

			if (GetBinding().IsRuntimeBinding())
			{
				StringBuilder << TEXT(" = ");
				if (GetBinding().GetConversionFunctionFieldPath().IsValid())
				{
					if (Args.bUseDisplayName)
					{
						StringBuilder << TEXT('"');
					}
					StringBuilder << ConversionString;
					if (Args.bUseDisplayName)
					{
						StringBuilder << TEXT('"');
					}
					StringBuilder << TEXT(" ( ");
				}

				if (!GetBinding().HasComplexConversionFunction())
				{
					if (Args.bUseDisplayName)
					{
						StringBuilder << TEXT('"');
					}
					StringBuilder << SourceString;
					if (Args.bUseDisplayName)
					{
						StringBuilder << TEXT('"');
					}
				}

				if (GetBinding().GetConversionFunctionFieldPath().IsValid())
				{
					StringBuilder << TEXT(" )");
				}
			}
			else
			{
				StringBuilder << TEXT("()");
			}
		}
		else
		{
			StringBuilder << TEXT("!!Invalid Binding Error!!");
		}
	}

	if (Args.bAddSources)
	{
		AddNewLine();
		StringBuilder << TEXT("Sources: 0x");
		StringBuilder << FString::Printf(TEXT("%" UINT64_x_FMT), SourceBitField);
	}

	if (Args.bAddFlags)
	{
		AddNewLine();
		if ((Flags & (uint8)EFlags::OverrideExecuteMode) != 0)
		{
			StringBuilder << TEXT(", Mode: ");
			StringBuilder << StaticEnum<EMVVMExecutionMode>()->GetNameByValue((int64)ExecutionMode);
		}

		StringBuilder << TEXT(", Flags: ");

		bool bAddPipe = false;
		auto AddPipe = [&StringBuilder, &bAddPipe]()
			{
				if (bAddPipe)
				{
					StringBuilder << TEXT('|');
				}
				bAddPipe = true;
			};

		if ((Flags & (uint8)EFlags::OneWay) != 0)
		{
			AddPipe();
			StringBuilder << TEXT("OneWay");
		}
		if ((Flags & (uint8)EFlags::Shared) != 0)
		{
			AddPipe();
			StringBuilder << TEXT("Shared");
		}
		if ((Flags & (uint8)EFlags::OverrideExecuteMode) != 0)
		{
			AddPipe();
			StringBuilder << TEXT("OverrideExecuteMode");
		}
		if ((Flags & (uint8)EFlags::EnabledByDefault) != 0)
		{
			AddPipe();
			StringBuilder << TEXT("Enabled");
		}

		if (GetBinding().IsComplexBinding())
		{
			AddPipe();
			StringBuilder << TEXT("Complex");
		}
		else if (GetBinding().HasComplexConversionFunction())
		{
			AddPipe();
			StringBuilder << TEXT("ComplexConversion");
		}
		else if (GetBinding().HasSimpleConversionFunction())
		{
			AddPipe();
			StringBuilder << TEXT("SimpleConversion");
		}
	}

	return StringBuilder.ToString();
}
#endif

///////////////////////////////////////////////////////////////////////
// 
///////////////////////////////////////////////////////////////////////
#if UE_WITH_MVVM_DEBUGGING
FMVVMViewClass_EvaluateSource::FToStringArgs FMVVMViewClass_EvaluateSource::FToStringArgs::Short()
{
	FToStringArgs Result;
	Result.bUseDisplayName = false;
	return Result;
}

FMVVMViewClass_EvaluateSource::FToStringArgs FMVVMViewClass_EvaluateSource::FToStringArgs::All()
{
	return FToStringArgs();
}

FString FMVVMViewClass_EvaluateSource::ToString(const UMVVMViewClass* ViewClass, FToStringArgs Args) const
{
	TStringBuilder<1024> StringBuilder;

	if (ParentSource.IsValid())
	{
		StringBuilder << TEXT("Parent: ");
		StringBuilder << ViewClass->GetSource(ParentSource).GetName();
	}

	if (ParentFieldId.IsValid())
	{
		StringBuilder << TEXT("FieldId: ");
		StringBuilder << ParentFieldId.GetFieldName();
	}

	if (ToEvaluate.IsValid())
	{
		StringBuilder << TEXT("Source: ");
		StringBuilder << ViewClass->GetSource(ToEvaluate).GetName();
	}

	return StringBuilder.ToString();
}
#endif

///////////////////////////////////////////////////////////////////////
// 
///////////////////////////////////////////////////////////////////////
#if UE_WITH_MVVM_DEBUGGING
FMVVMViewClass_Event::FToStringArgs FMVVMViewClass_Event::FToStringArgs::Short()
{
	FToStringArgs Result;
	Result.bUseDisplayName = false;
	return Result;
}

FMVVMViewClass_Event::FToStringArgs FMVVMViewClass_Event::FToStringArgs::All()
{
	FToStringArgs Result;
	Result.bUseDisplayName = true;
	return Result;
}

FString FMVVMViewClass_Event::ToString(const UMVVMViewClass* ViewClass, FToStringArgs Args) const
{
	TStringBuilder<1024> StringBuilder;

	if (GetMulticastDelegatePath().IsValid())
	{
		StringBuilder << TEXT("Event: ");

		if (Args.bUseDisplayName)
		{
			StringBuilder << TEXT('"');
		}

		TValueOrError<FString, FString> SourceFieldPathString = ViewClass->GetBindingLibrary().FieldPathToString(GetMulticastDelegatePath(), Args.bUseDisplayName);
		StringBuilder << (SourceFieldPathString.HasValue() ? SourceFieldPathString.StealValue() : SourceFieldPathString.StealError());

		if (Args.bUseDisplayName)
		{
			StringBuilder << TEXT("\"\n");
		}
	}

	if (SourceToReevaluate.IsValid())
	{
		StringBuilder << TEXT("SourceName: ");
		StringBuilder << ViewClass->GetSource(SourceToReevaluate).GetName();
	}

	StringBuilder << TEXT(", Function: ");
	StringBuilder << GetUserWidgetFunctionName();

	return StringBuilder.ToString();
}
#endif

///////////////////////////////////////////////////////////////////////
// 
///////////////////////////////////////////////////////////////////////

void UMVVMViewClass::Initialize(UUserWidget* UserWidget)
{
	ensure(!UserWidget->GetExtensions(UMVVMView::StaticClass()).ContainsByPredicate([this](const UUserWidgetExtension* Extension) { return CastChecked<const UMVVMView>(Extension)->GetViewClass() == this; }));

	UMVVMView* View = UserWidget->AddExtension<UMVVMView>();
	if (ensure(View))
	{
		View->SetFlags(RF_Transient);
		View->ConstructView(this);
	}
}

#if WITH_EDITOR
void UMVVMViewClass::InitializeInEditor(UUserWidget* UserWidget)
{
	// Design-time (designer canvas) counterpart of Initialize. The view is attached dormant -
	// ConstructView only sets up state; the editor's binding-preview feature explicitly drives
	// InitializeSources/InitializeBindings when its toggle turns on, so a design-time widget
	// stays inert (and free) while the preview is off.
	// UUserWidget::Initialize can run more than once for the same design-time widget; unlike
	// the runtime path, tolerate an already-attached view instead of asserting.
	if (UserWidget->GetExtension<UMVVMView>() == nullptr)
	{
		// The compiled binding library resolves its property paths in Construct's ViewCounter
		// pairing, which design-time views bypass; load it here (once per class instance) and
		// keep it loaded - see bLibraryLoadedForDesignTime. Registering for compile
		// notifications keeps the resolved properties from dangling when a source blueprint
		// (e.g. the viewmodel) recompiles while the designer is open.
		if (!bLibraryLoadedForDesignTime)
		{
			if (ViewCounter == 0)
			{
				LoadBindingLibrary();
			}
			bLibraryLoadedForDesignTime = true;

			if (GEditor && !BlueprintCompiledHandle.IsValid())
			{
				FModelViewViewModelModule& Module = FModuleManager::GetModuleChecked<FModelViewViewModelModule>("ModelViewViewModel");
				BlueprintCompiledHandle = Module.OnBlueprintCompiled.AddUObject(this, &UMVVMViewClass::HandleBlueprintCompiled);
			}
		}

		UMVVMView* View = UserWidget->AddExtension<UMVVMView>();
		if (ensure(View))
		{
			View->SetFlags(RF_Transient);
			View->ConstructView(this);
		}
	}
}
#endif

void UMVVMViewClass::LoadBindingLibrary()
{
	BindingLibrary.Load();

	// Fixup the FieldIds
	for (const FMVVMViewClass_Source& Source : Sources)
	{
		const TArrayView<const FMVVMViewClass_FieldId> SourceFieldIds = Source.GetFieldIds();
		if (SourceFieldIds.Num() > 0)
		{
			const UClass* SourceClass = CastChecked<UClass>(Source.GetSourceClass());
			check(SourceClass->ImplementsInterface(UNotifyFieldValueChanged::StaticClass()));
			TScriptInterface<INotifyFieldValueChanged> Interface = SourceClass->GetDefaultObject();

			for (const FMVVMViewClass_FieldId& SourceFieldId : SourceFieldIds)
			{
				UE::FieldNotification::FFieldId FieldId = Interface->GetFieldNotificationDescriptor().GetField(SourceClass, SourceFieldId.GetName());
				const_cast<FMVVMViewClass_FieldId&>(SourceFieldId).FieldIndex = FieldId.GetIndex();
			}
		}
	}
}


void UMVVMViewClass::Construct(UUserWidget* UserWidget)
{
	++ViewCounter;
	ensure(ViewCounter <= std::numeric_limits<int32>::max());

	if (ViewCounter == 1)
	{
#if WITH_EDITOR
		// Already loaded (and kept loaded) by a design-time view.
		if (!bLibraryLoadedForDesignTime)
#endif
		{
			LoadBindingLibrary();
		}
	}

#if WITH_EDITOR
	// One tracked registration per class instance; the handler only sets a dirty flag, so views
	// beyond the first need no additional entries.
	if (GEditor && !BlueprintCompiledHandle.IsValid())
	{
		FModelViewViewModelModule& Module = FModuleManager::GetModuleChecked<FModelViewViewModelModule>("ModelViewViewModel");
		BlueprintCompiledHandle = Module.OnBlueprintCompiled.AddUObject(this, &UMVVMViewClass::HandleBlueprintCompiled);
	}
#endif
}


void UMVVMViewClass::Destruct(UUserWidget* UserWidget)
{
#if WITH_EDITOR
	if (UserWidget)
	{
		bool bIsAnyViewFromThisClass = false;
		for (UUserWidgetExtension* Extension : UserWidget->GetExtensions(UMVVMView::StaticClass()))
		{
			if (UMVVMView* View = Cast<UMVVMView>(Extension))
			{
				if (View->GetViewClass() == this)
				{
					bIsAnyViewFromThisClass = true;
					break;
				}
			}
		}

		if (!bIsAnyViewFromThisClass)
		{
			return;
		}
	}
#endif

	--ViewCounter;
	ensure(ViewCounter >= 0);
	if (ViewCounter == 0)
	{
#if WITH_EDITOR
		// A design-time view may still be alive on the designer canvas (GC-only teardown);
		// keep the library loaded while it holds the design-time load.
		if (!bLibraryLoadedForDesignTime)
#endif
		{
			BindingLibrary.Unload();
		}
	}

#if WITH_EDITOR
	// Keep listening while any runtime view or the design-time hold still needs the library
	// marked dirty on compiles; only the last consumer removes the registration.
	if (GEditor && BlueprintCompiledHandle.IsValid() && ViewCounter == 0 && !bLibraryLoadedForDesignTime)
	{
		FModelViewViewModelModule& Module = FModuleManager::GetModuleChecked<FModelViewViewModelModule>("ModelViewViewModel");
		Module.OnBlueprintCompiled.Remove(BlueprintCompiledHandle);
		BlueprintCompiledHandle.Reset();
	}
#endif
}

#if WITH_EDITOR
void UMVVMViewClass::BeginDestroy()
{
	// Remove from the module delegate the registration was added to; the module can already be
	// gone during shutdown, in which case its delegate died with it.
	if (BlueprintCompiledHandle.IsValid())
	{
		if (FModelViewViewModelModule* Module = FModuleManager::GetModulePtr<FModelViewViewModelModule>("ModelViewViewModel"))
		{
			Module->OnBlueprintCompiled.Remove(BlueprintCompiledHandle);
		}
		BlueprintCompiledHandle.Reset();
	}
	Super::BeginDestroy();
}

void UMVVMViewClass::HandleBlueprintCompiled()
{
	// do not keep property alive of potential dead BP class.
	if (ViewCounter > 0 || bLibraryLoadedForDesignTime)
	{
		BindingLibraryDirty.store(true, std::memory_order_relaxed);
	}
}

void UMVVMViewClass::ReloadIfDirty() const
{
	if (BindingLibraryDirty.load(std::memory_order_relaxed))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMVVMViewClass::ReloadIfDirty);
		UMVVMViewClass* MutableThis = const_cast<UMVVMViewClass*>(this);
		MutableThis->BindingLibraryDirty.store(false, std::memory_order_relaxed);
		MutableThis->BindingLibrary.Unload();
		MutableThis->BindingLibrary.Load();
	}
}

#endif

#if UE_WITH_MVVM_DEBUGGING
UMVVMViewClass::FToStringArgs UMVVMViewClass::FToStringArgs::Short()
{
	FToStringArgs Result;
	Result.Source = FMVVMViewClass_Source::FToStringArgs::Short();
	Result.Binding = FMVVMViewClass_Binding::FToStringArgs::Short();
	Result.Event = FMVVMViewClass_Event::FToStringArgs::Short();
	return Result;
}

UMVVMViewClass::FToStringArgs UMVVMViewClass::FToStringArgs::All()
{
	FToStringArgs Result;
	Result.Source = FMVVMViewClass_Source::FToStringArgs::All();
	Result.Binding = FMVVMViewClass_Binding::FToStringArgs::All();
	Result.Event = FMVVMViewClass_Event::FToStringArgs::All();
	return Result;
}

FString UMVVMViewClass::ToString(FToStringArgs Args) const
{
	bool bPreviousLoad = ViewCounter > 0;
#if WITH_EDITOR
	// A design-time view can hold the library loaded while ViewCounter == 0; the debug dump must
	// not load/unload around that hold or the preview evaluates against an unloaded library.
	bPreviousLoad = bPreviousLoad || bLibraryLoadedForDesignTime;
#endif
	if (!bPreviousLoad)
	{
		const_cast<UMVVMViewClass*>(this)->BindingLibrary.Load();
	}

	TStringBuilder<2048> Builder;
	Builder << TEXT("Sources: ");
	for (int32 Index = 0; Index < GetSources().Num(); ++Index)
	{
		const FMVVMViewClass_Source& Source = GetSources()[Index];
		Builder << TEXT("\n");
		Builder << TEXT('(') << Index << TEXT(')');
		Builder << Source.ToString(this, Args.Source);
	}

	Builder << TEXT("\nBindings: ");
	Builder << TEXT("Sources: ");
	for (int32 Index = 0; Index < GetBindings().Num(); ++Index)
	{
		const FMVVMViewClass_Binding& Binding = GetBindings()[Index];
		Builder << TEXT("\n");
		Builder << TEXT('(') << Index << TEXT(')');
		Builder << Binding.ToString(this, Args.Binding);
	}

	Builder << TEXT("\nEvaluates: ");
	for (int32 Index = 0; Index < GetEvaluateSources().Num(); ++Index)
	{
		const FMVVMViewClass_EvaluateSource& EvaluateSource = GetEvaluateSources()[Index];
		Builder << TEXT("\n");
		Builder << TEXT('(') << Index << TEXT(')');
		Builder << EvaluateSource.ToString(this, Args.Evaluate);
	}

	Builder << TEXT("\nEvents: ");
	for (int32 Index = 0; Index < GetEvents().Num(); ++Index)
	{
		const FMVVMViewClass_Event& Event = GetEvents()[Index];
		Builder << TEXT("\n");
		Builder << TEXT('(') << Index << TEXT(')');
		Builder << Event.ToString(this, Args.Event);
	}

	if (!bPreviousLoad)
	{
#if WITH_EDITOR
		const_cast<UMVVMViewClass*>(this)->BindingLibrary.Unload();
#endif
	}

	return Builder.ToString();
}
#endif

#undef LOCTEXT_NAMESPACE
