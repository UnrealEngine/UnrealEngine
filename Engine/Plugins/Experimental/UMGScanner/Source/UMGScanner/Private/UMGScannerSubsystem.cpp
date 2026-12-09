// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerSubsystem.h"

#include "Components/Widget.h"
#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Types/ReflectionMetadata.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UMGScannerActionListBuilder.h"
#include "UMGScannerConnectionReader.h"
#include "UMGScannerEffectReader.h"
#include "WHRefCache.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UMGScannerSubsystem)

UUMGScannerSubsystem* UUMGScannerSubsystem::Get()
{
	return GEngine ? GEngine->GetEngineSubsystem<UUMGScannerSubsystem>() : nullptr;
}

UObject* UUMGScannerSubsystem::ResolveToolDispatchTarget() const
{
	return Get();
}

bool UUMGScannerSubsystem::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}

namespace
{
	/** The UMG widget behind a ref, or null after raising a script error that names Caller. */
	const UWidget* ResolveWidget(const FString& Widget, const TCHAR* Caller)
	{
		const TSharedPtr<SWidget> SlateWidget = UE::WidgetHelper::FWidgetRefCache::Get().ResolveRef(FStringView(Widget));
		if (!SlateWidget.IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: Ref '%s' is unknown or the widget no longer exists."), Caller, *Widget));
			return nullptr;
		}

		// UMG attaches the reflection metadata when it builds the Slate widget, so no game code runs here.
		const TSharedPtr<FReflectionMetaData> Reflection = SlateWidget->GetMetaData<FReflectionMetaData>();
		const UWidget* ResolvedWidget = Reflection.IsValid() ? Cast<UWidget>(Reflection->SourceObject.Get()) : nullptr;
		if (!ResolvedWidget)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: Ref '%s' is a Slate widget with no UMG widget."), Caller, *Widget));
		}
		return ResolvedWidget;
	}
}

FUMGScannerActionList UUMGScannerSubsystem::GetActions(const FString& Widget, int32 MaxDepth, bool bIncludeNestedUserWidgets) const
{
	const UWidget* ResolvedWidget = ResolveWidget(Widget, TEXT("GetActions"));
	return ResolvedWidget ? UE::UMGScanner::BuildActionList(*ResolvedWidget, MaxDepth, bIncludeNestedUserWidgets) : FUMGScannerActionList();
}

FUMGScannerEffectList UUMGScannerSubsystem::GetActionEffects(const FString& Widget, FName ActionName, int32 MaxDepth) const
{
	const UWidget* ResolvedWidget = ResolveWidget(Widget, TEXT("GetActionEffects"));
	if (!ResolvedWidget)
	{
		return {};
	}

	const TOptional<TArray<UE::UMGScanner::FBoundFunction>> Functions = UE::UMGScanner::ReadActionFunctions(*ResolvedWidget, ActionName);
	if (!Functions)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetActionEffects: %s lists no action '%s'."),
			*ResolvedWidget->GetClass()->GetName(), *ActionName.ToString()));
		return {};
	}
	return UE::UMGScanner::ReadEffects(*ResolvedWidget, *Functions, MaxDepth);
}

FUMGScannerEffectList UUMGScannerSubsystem::GetFunctionEffects(const FString& Widget, FName FunctionName, int32 MaxDepth) const
{
	const UWidget* ResolvedWidget = ResolveWidget(Widget, TEXT("GetFunctionEffects"));
	if (!ResolvedWidget)
	{
		return {};
	}
	if (!ResolvedWidget->FindFunction(FunctionName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("GetFunctionEffects: %s has no function '%s'."),
			*ResolvedWidget->GetClass()->GetName(), *FunctionName.ToString()));
		return {};
	}

	const UE::UMGScanner::FBoundFunction Function{ ResolvedWidget, FunctionName };
	return UE::UMGScanner::ReadEffects(*ResolvedWidget, MakeArrayView(&Function, 1), MaxDepth);
}
