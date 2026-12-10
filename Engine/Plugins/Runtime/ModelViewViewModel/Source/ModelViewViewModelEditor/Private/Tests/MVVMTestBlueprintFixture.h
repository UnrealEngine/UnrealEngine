// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMEditorSubsystem.h"
#include "MVVMPropertyPath.h"
#include "Tests/MVVMViewBlueprintPreCompileTest.h"
#include "Types/MVVMFieldVariant.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "View/MVVMView.h"
#include "View/MVVMViewClass.h"
#include "WidgetBlueprint.h"

namespace UE::MVVM::Private
{

#if WITH_METADATA
/** Package metadata entries whose key no longer resolves to a live object of the package. */
inline TArray<FSoftObjectPath> FindOrphanedMetaDataKeys(UPackage* Package)
{
	TArray<FSoftObjectPath> Result;
	for (const TPair<FSoftObjectPath, TMap<FName, FString>>& Entry : Package->GetMetaData().ObjectMetaDataMap)
	{
		UObject* Object = Entry.Key.ResolveObject();
		if (Object == nullptr || Object->GetPackage() != Package)
		{
			Result.Add(Entry.Key);
		}
	}
	return Result;
}
#endif // WITH_METADATA

/** A ViewModel Blueprint and a Widget Blueprint with an MVVM view that uses it, created in Outer. */
struct FTransientMVVMBlueprintFixture
{
	/** CreateBlueprint makes the Blueprints standalone; clear it so a garbage collection can reclaim them after the test. */
	~FTransientMVVMBlueprintFixture()
	{
		for (UBlueprint* Blueprint : { static_cast<UBlueprint*>(WidgetBlueprint), ViewModelBlueprint })
		{
			if (Blueprint)
			{
				Blueprint->ClearFlags(RF_Standalone);
			}
		}
	}

	bool TryInitialize(FAutomationTestBase& Test, const TCHAR* FixtureName, UObject* Outer = GetTransientPackage())
	{
		const FName ViewModelBlueprintName = MakeUniqueObjectName(
			Outer,
			UBlueprint::StaticClass(),
			FName(*FString::Printf(TEXT("%sViewModel"), FixtureName)));
		ViewModelBlueprint = FKismetEditorUtilities::CreateBlueprint(
			UMVVMViewBlueprintPreCompileTestViewModel::StaticClass(),
			Outer,
			ViewModelBlueprintName,
			BPTYPE_Normal,
			UBlueprint::StaticClass(),
			UBlueprintGeneratedClass::StaticClass(),
			NAME_None);
		if (!Test.TestNotNull(TEXT("A transient ViewModel Blueprint was created"), ViewModelBlueprint))
		{
			return false;
		}

		FKismetEditorUtilities::CompileBlueprint(ViewModelBlueprint);
		ViewModelClass = ViewModelBlueprint->GeneratedClass;
		if (!Test.TestNotNull(TEXT("The ViewModel Blueprint generated a class"), ViewModelClass))
		{
			return false;
		}

		const FName WidgetBlueprintName = MakeUniqueObjectName(
			Outer,
			UWidgetBlueprint::StaticClass(),
			FName(*FString::Printf(TEXT("%sWidget"), FixtureName)));
		WidgetBlueprint = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(
			UMVVMViewBlueprintPreCompileTestWidget::StaticClass(),
			Outer,
			WidgetBlueprintName,
			BPTYPE_Normal,
			UWidgetBlueprint::StaticClass(),
			UWidgetBlueprintGeneratedClass::StaticClass(),
			NAME_None));
		if (!Test.TestNotNull(TEXT("A transient Widget Blueprint was created"), WidgetBlueprint))
		{
			return false;
		}
		WidgetBlueprint->bCanCallInitializedWithoutPlayerContext = true;

		EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMVVMEditorSubsystem>() : nullptr;
		if (EditorSubsystem == nullptr)
		{
			Test.AddError(TEXT("The MVVM editor subsystem is not available"));
			return false;
		}

		BlueprintView = EditorSubsystem->RequestView(WidgetBlueprint);
		if (!Test.TestNotNull(TEXT("The Widget Blueprint has an MVVM view"), BlueprintView))
		{
			return false;
		}

		ViewModelId = EditorSubsystem->AddViewModel(WidgetBlueprint, ViewModelClass);
		if (!Test.TestTrue(TEXT("The Blueprint ViewModel was added to the widget"), ViewModelId.IsValid()))
		{
			return false;
		}

		ViewModelContext = BlueprintView->FindViewModel(ViewModelId);
		if (!Test.TestNotNull(TEXT("The Blueprint ViewModel context exists"), ViewModelContext))
		{
			return false;
		}
		ViewModelContext->CreationType = EMVVMBlueprintViewModelContextCreationType::CreateInstance;
		return true;
	}

	/**
	 * Binds the ViewModel Value to the widget Value,
	 * or to the Blueprint variable DestinationVariable when set (compile the widget first so the variable exists).
	 */
	bool TryAddValueBinding(FAutomationTestBase& Test, FName DestinationVariable = NAME_None)
	{
		FProperty* ViewModelValueProperty =
			ViewModelClass->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMVVMViewBlueprintPreCompileTestViewModel, Value));
		const UClass* DestinationClass = DestinationVariable.IsNone()
			? UMVVMViewBlueprintPreCompileTestWidget::StaticClass()
			: WidgetBlueprint->SkeletonGeneratedClass.Get();
		const FName DestinationName = DestinationVariable.IsNone()
			? GET_MEMBER_NAME_CHECKED(UMVVMViewBlueprintPreCompileTestWidget, Value)
			: DestinationVariable;
		FProperty* WidgetValueProperty = DestinationClass ? DestinationClass->FindPropertyByName(DestinationName) : nullptr;
		if (!Test.TestNotNull(TEXT("The ViewModel value property exists"), ViewModelValueProperty)
			|| !Test.TestNotNull(TEXT("The widget value property exists"), WidgetValueProperty))
		{
			return false;
		}

		FMVVMBlueprintPropertyPath SourcePath;
		SourcePath.SetViewModelId(ViewModelId);
		SourcePath.SetPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(ViewModelValueProperty));

		FMVVMBlueprintPropertyPath DestinationPath;
		DestinationPath.SetSelfContext();
		DestinationPath.SetPropertyPath(WidgetBlueprint, UE::MVVM::FMVVMConstFieldVariant(WidgetValueProperty));

		FMVVMBlueprintViewBinding& Binding = EditorSubsystem->AddBinding(WidgetBlueprint);
		EditorSubsystem->SetSourcePathForBinding(WidgetBlueprint, Binding, SourcePath);
		EditorSubsystem->SetDestinationPathForBinding(WidgetBlueprint, Binding, DestinationPath, false);
		return true;
	}

	UWidgetBlueprintGeneratedClass* CompileWidget(FAutomationTestBase& Test, EBlueprintCompileOptions Options = EBlueprintCompileOptions::None)
	{
		FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, Options);
		WidgetClass = Cast<UWidgetBlueprintGeneratedClass>(WidgetBlueprint->GeneratedClass);
		Test.TestNotNull(TEXT("The Widget Blueprint generated a widget class"), WidgetClass);
		return WidgetClass;
	}

	UBlueprint* ViewModelBlueprint = nullptr;
	UClass* ViewModelClass = nullptr;
	UWidgetBlueprint* WidgetBlueprint = nullptr;
	UMVVMEditorSubsystem* EditorSubsystem = nullptr;
	UMVVMBlueprintView* BlueprintView = nullptr;
	FMVVMBlueprintViewModelContext* ViewModelContext = nullptr;
	UWidgetBlueprintGeneratedClass* WidgetClass = nullptr;
	FGuid ViewModelId;
};

/** A preview instance of a compiled widget with its MVVM view constructed, destructed when the struct goes out of scope. */
struct FScopedConstructedView
{
	~FScopedConstructedView()
	{
		if (View && View->IsConstructed())
		{
			View->Destruct();
		}

		if (bViewClassConstructed)
		{
			ViewClass->Destruct(Widget);
		}
	}

	bool TryConstruct(FAutomationTestBase& Test, UWidgetBlueprintGeneratedClass* WidgetClass, const TCHAR* InstanceName)
	{
		ViewClass = WidgetClass ? WidgetClass->GetExtension<UMVVMViewClass>(false) : nullptr;
		if (!Test.TestNotNull(TEXT("The generated widget class has an MVVM view class"), ViewClass))
		{
			return false;
		}

		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!Test.TestNotNull(TEXT("The editor world is available"), World))
		{
			return false;
		}

		Widget = CreateWidget<UUserWidget>(World, WidgetClass, MakeUniqueObjectName(World, WidgetClass, InstanceName));
		if (!Test.TestNotNull(TEXT("The preview widget was created"), Widget))
		{
			return false;
		}
		Widget->SetDesignerFlags(EWidgetDesignFlags::Previewing);

		View = Widget->GetExtension<UMVVMView>();
		if (!Test.TestNotNull(TEXT("The preview widget has an MVVM view"), View))
		{
			return false;
		}

		ViewClass->Construct(Widget);
		bViewClassConstructed = true;
		View->Construct();
		return true;
	}

	/** The view source created for SourceClass, or nullptr when the compiled view has none. */
	const FMVVMView_Source* FindSource(const UClass* SourceClass) const
	{
		const TArrayView<const FMVVMViewClass_Source> ClassSources = ViewClass->GetSources();
		for (int32 SourceIndex = 0; SourceIndex < ClassSources.Num(); ++SourceIndex)
		{
			if (ClassSources[SourceIndex].GetSourceClass() == SourceClass)
			{
				return &View->GetSources()[SourceIndex];
			}
		}
		return nullptr;
	}

	UMVVMViewClass* ViewClass = nullptr;
	UMVVMView* View = nullptr;
	UUserWidget* Widget = nullptr;
	bool bViewClassConstructed = false;
};

} // namespace UE::MVVM::Private

#endif // WITH_AUTOMATION_WORKER
