// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Bindings/ConversionLibraries/MVVMSlateBrushConversionLibrary.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Guid.h"
#include "MVVMBlueprintPin.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMDeveloperProjectSettings.h"
#include "MVVMPropertyPath.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintFactory.h"

#if WITH_AUTOMATION_WORKER

/** Helpers shared by the MVVM editor automation tests. */
namespace UE::MVVM::Private::EditorTestHelpers
{
	/** A new widget blueprint in a unique transient package. */
	inline UWidgetBlueprint* CreateWidgetBlueprint(const TCHAR* BaseName)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/%s_%s"), BaseName, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		UWidgetBlueprintFactory* Factory = NewObject<UWidgetBlueprintFactory>();
		Factory->ParentClass = UUserWidget::StaticClass();
		return Cast<UWidgetBlueprint>(Factory->FactoryCreateNew(UWidgetBlueprint::StaticClass(), Package, BaseName, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
	}

	/** Lets the garbage collector delete the blueprint; the undo buffer may still reference it. */
	inline void ReleaseWidgetBlueprint(UWidgetBlueprint* WidgetBlueprint)
	{
		WidgetBlueprint->GetPackage()->SetDirtyFlag(false);
		WidgetBlueprint->ClearFlags(RF_Public | RF_Standalone);
	}

	/** A compiled widget blueprint whose root is the variable image "Img". */
	inline UWidgetBlueprint* CreateWidgetBlueprintWithImage(const TCHAR* BaseName)
	{
		UWidgetBlueprint* WidgetBlueprint = CreateWidgetBlueprint(BaseName);
		if (WidgetBlueprint)
		{
			UImage* Image = WidgetBlueprint->WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("Img"));
			Image->bIsVariable = true;
			WidgetBlueprint->WidgetTree->RootWidget = Image;
			FKismetEditorUtilities::CompileBlueprint(WidgetBlueprint, EBlueprintCompileOptions::SkipSave | EBlueprintCompileOptions::SkipGarbageCollection);
		}
		return WidgetBlueprint;
	}

	/** The path Img.Brush. */
	inline FMVVMBlueprintPropertyPath MakeImageBrushPath(UWidgetBlueprint* WidgetBlueprint)
	{
		FMVVMBlueprintPropertyPath Path;
		Path.SetWidgetName(TEXT("Img"));
		Path.AppendPropertyPath(WidgetBlueprint, FMVVMConstFieldVariant(FindFProperty<FProperty>(UImage::StaticClass(), TEXT("Brush"))));
		return Path;
	}

	/** A conversion function with MVVMBindToDestination metadata (its Brush argument receives the path the binding writes to). */
	inline const UFunction* GetBindToDestinationFunction()
	{
		return UMVVMSlateBrushConversionLibrary::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UMVVMSlateBrushConversionLibrary, Conv_SetScalarParameter));
	}

	/** The saved Brush argument of a conversion created from GetBindToDestinationFunction. */
	inline const FMVVMBlueprintPin* FindBrushPin(const UMVVMBlueprintViewConversionFunction* Conversion)
	{
		return Conversion ? Conversion->GetPins().FindByPredicate([](const FMVVMBlueprintPin& Pin) { return Pin.GetId().ToString() == TEXT("Brush"); }) : nullptr;
	}

	/**
	 * Uses the in-process clipboard (the system clipboard is not available with -nullrhi) and restores the previous state when destroyed.
	 * CVar is null when the in-process clipboard can't be enabled; the system clipboard is then left untouched.
	 */
	struct FScopedInProcessClipboard
	{
		IConsoleVariable* CVar = nullptr;
		bool bPrevious = false;
		FString PreviousClipboard;

		FScopedInProcessClipboard()
		{
			CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Platform.UseInProcessClipboard"));
			if (CVar)
			{
				bPrevious = CVar->GetBool();
				CVar->Set(true, ECVF_SetByCode);
				if (CVar->GetBool())
				{
					FPlatformApplicationMisc::ClipboardPaste(PreviousClipboard);
				}
				else
				{
					// A higher priority setting keeps the system clipboard: report the clipboard as unavailable rather than overwrite it.
					CVar = nullptr;
				}
			}
		}

		~FScopedInProcessClipboard()
		{
			if (CVar)
			{
				FPlatformApplicationMisc::ClipboardCopy(*PreviousClipboard);
				CVar->Set(bPrevious, ECVF_SetByCode);
			}
		}
	};

	/** Events and conditions can be disabled in the project settings: allows them for the lifetime of the object. */
	struct FScopedAllowEventsAndConditions
	{
		TGuardValue<bool> AllowBindingEvent{ GetMutableDefault<UMVVMDeveloperProjectSettings>()->bAllowBindingEvent, true };
		TGuardValue<bool> AllowConditionBinding{ GetMutableDefault<UMVVMDeveloperProjectSettings>()->bAllowConditionBinding, true };
	};
}

#endif // WITH_AUTOMATION_WORKER
