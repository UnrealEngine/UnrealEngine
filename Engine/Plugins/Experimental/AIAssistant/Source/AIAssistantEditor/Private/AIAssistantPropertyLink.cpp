// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantPropertyLink.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "BlueprintEditor.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IDetailsView.h"
#include "PlatformHttp.h"
#include "PropertyPath.h"
#include "SKismetInspector.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "AIAssistantLog.h"

namespace UE::AIAssistant
{
	FString SplitPropertyLink(const FString& Link, FString& OutAssetPath)
	{
		OutAssetPath = Link;
		// A graph, node or property name can contain a question mark, so the link splits at the first one whose query
		// names a property.
		const FString PropertyKey = TEXT("property=");
		for (int32 QueryStart = 0; QueryStart < Link.Len(); ++QueryStart)
		{
			if (Link[QueryStart] != TEXT('?'))
			{
				continue;
			}
			TArray<FString> Parameters;
			Link.RightChop(QueryStart + 1).ParseIntoArray(Parameters, TEXT("&"));
			for (const FString& Parameter : Parameters)
			{
				if (Parameter.StartsWith(PropertyKey))
				{
					OutAssetPath = Link.Left(QueryStart);
					return FPlatformHttp::UrlDecode(Parameter.RightChop(PropertyKey.Len()));
				}
			}
		}
		return FString();
	}

	FProperty* FindPropertyForLink(const UClass* Class, const FString& Name)
	{
		if (!Class || Name.IsEmpty())
		{
			return nullptr;
		}
		// FNAME_Find returns None for a name never registered, where FNAME_Add would add one the page sent.
		const FName PropertyName(*Name, FNAME_Find);
		if (!PropertyName.IsNone())
		{
			if (FProperty* Property = Class->FindPropertyByName(PropertyName))
			{
				return Property;
			}
		}
		// Agents also name a property the way the details panel shows it, such as "Max Health" for MaxHealth.
		for (TFieldIterator<FProperty> It(Class); It; ++It)
		{
			if (It->GetDisplayNameText().ToString().Equals(Name, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	bool ShowBlueprintProperty(const FSoftObjectPath& ObjectPath, const FString& PropertyName)
	{
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		const FAssetData Data = AssetRegistry.GetAssetByObjectPath(AssetRegistry.GetRedirectedObjectPath(ObjectPath).GetWithoutSubPath());
		if (!GEditor || !ObjectPath.GetSubPathString().IsEmpty() || !Data.IsValid() || !Data.IsInstanceOf<UBlueprint>())
		{
			return false;
		}
		UBlueprint* const Blueprint = Cast<UBlueprint>(Data.GetAsset());
		UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		if (!Blueprint || !AssetEditorSubsystem->OpenEditorForAsset(Blueprint))
		{
			return false;
		}
		// Other Blueprint types, such as Widget Blueprints, open their own editors, which show defaults differently.
		IAssetEditorInstance* const Editor = AssetEditorSubsystem->FindEditorForAsset(Blueprint, /*bFocusIfOpen=*/true);
		if (!Editor || Editor->GetEditorName() != FName(TEXT("BlueprintEditor")))
		{
			UE_LOGF(LogAIAssistant, Warning, "Property links open only the Blueprint editor, so %ls is open without '%ls'", *ObjectPath.ToString(), *PropertyName);
			return true;
		}
		FBlueprintEditor* const BlueprintEditor = static_cast<FBlueprintEditor*>(Editor);
		BlueprintEditor->StartEditingDefaults(/*bAutoFocus=*/true, /*bForceRefresh=*/true);
		const FProperty* const Property = FindPropertyForLink(Blueprint->GeneratedClass, PropertyName);
		if (!Property)
		{
			UE_LOGF(LogAIAssistant, Warning, "Property not found, so only the Class Defaults are open: %ls?property=%ls", *ObjectPath.ToString(), *PropertyName);
			FNotificationInfo Notification(FText::Format(
				NSLOCTEXT("AIAssistantPropertyLink", "PropertyNotFound", "Couldn't find '{0}' in {1}."),
				FText::FromString(PropertyName), FText::FromString(Blueprint->GetName())));
			Notification.ExpireDuration = 4.0f;
			FSlateNotificationManager::Get().AddNotification(Notification);
			return true;
		}
		// A data-only Blueprint shows its defaults in the defaults editor; others show them in the inspector. The inspector
		// rebuilds its tree on its next Slate tick, which can come after this frame's, so the highlight waits two frames.
		TArray<TWeakPtr<IDetailsView>> Views = {
			BlueprintEditor->GetInspector()->GetPropertyView(), BlueprintEditor->GetDefaultEditor()->GetPropertyView() };
		int32 FramesLeft = 2;
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Views = MoveTemp(Views), WeakProperty = TWeakFieldPtr<FProperty>(const_cast<FProperty*>(Property)), FramesLeft](float) mutable -> bool
			{
				if (--FramesLeft > 0)
				{
					return true;
				}
				if (WeakProperty.IsValid())
				{
					const TSharedRef<FPropertyPath> Path = FPropertyPath::Create(WeakProperty);
					for (const TWeakPtr<IDetailsView>& WeakView : Views)
					{
						if (const TSharedPtr<IDetailsView> View = WeakView.Pin())
						{
							View->HighlightProperty(*Path);
						}
					}
				}
				return false;
			}));
		return true;
	}
}
