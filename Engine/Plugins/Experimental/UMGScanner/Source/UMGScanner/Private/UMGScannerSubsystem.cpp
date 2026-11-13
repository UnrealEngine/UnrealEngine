// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGScannerSubsystem.h"

#include "Components/Widget.h"
#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Types/ReflectionMetadata.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "UMGScannerActionListBuilder.h"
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
