// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicAssetDefinitions.h"

#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "Input/Reply.h"
#include "Styling/SlateStyleRegistry.h"
#include "SubsonicCollectionTags.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEventCollectionEditor.h"
#include "SubsonicEventCollectionObjects.h"
#include "Widgets/Input/SButton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicAssetDefinitions)

#define LOCTEXT_NAMESPACE "SubsonicEditor"


namespace UE::Subsonic
{
	namespace AssetDefinitionsPrivate
	{
		const FSlateBrush& GetSlateBrushSafe(FName InName)
		{
			const ISlateStyle* Style = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle");
			if (ensureMsgf(Style, TEXT("Missing slate style 'SubsonicStyle'")))
			{
				const FSlateBrush* Brush = Style->GetBrush(InName);
				if (ensureMsgf(Brush, TEXT("Missing brush '%s'"), *InName.ToString()))
				{
					return *Brush;
				}
			}

			if (const FSlateBrush* NoBrush = FAppStyle::GetBrush("NoBrush"))
			{
				return *NoBrush;
			}

			static const FSlateBrush NullBrush;
			return NullBrush;
		}

		const FSlateBrush* GetClassBrush(const FAssetData& InAssetData, FName InClassName, bool bIsThumbnail = false)
		{
			FString BrushName = FString::Printf(TEXT("SubsonicEditor.%s"), *InClassName.ToString());
			BrushName += bIsThumbnail ? TEXT(".Thumbnail") : TEXT(".Icon");
			return &GetSlateBrushSafe(*BrushName);
		}

		USubsonicEditorSubsystem* GetEditorSubsystem()
		{
			return GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		}

		// The preview event the asset tag names, which the collection holds only while it can play it.
		FName GetTaggedPreviewEventName(const FAssetData& AssetData)
		{
			FString EventName;
			return AssetData.GetTagValue(Core::CollectionAssetTags::TagName_BrowserPreviewEvent, EventName) && !EventName.IsEmpty() ? FName(*EventName) : NAME_None;
		}

		// The preview event as the collection holds it now when it is loaded, as the tag a tile read when it was made can be
		// out of date, else as the tag names it.
		FName GetPreviewEventName(const FAssetData& AssetData)
		{
			if (const USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(AssetData.FastGetAsset(false /* bLoad */)))
			{
				const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
				const FName EventName = Definition.GetBrowserPreviewSettings().EventName;
				return Definition.CanBrowserPreviewEvent(EventName) ? EventName : NAME_None;
			}
			return GetTaggedPreviewEventName(AssetData);
		}

		bool IsPreviewPlaying(const FAssetData& AssetData)
		{
			const USubsonicEditorSubsystem* EditorSubsystem = GetEditorSubsystem();
			return EditorSubsystem && EditorSubsystem->IsEventCollectionPreviewPlayingAt(AssetData.GetSoftObjectPath());
		}

		void TogglePreview(USubsonicEventCollection& Collection)
		{
			if (USubsonicEditorSubsystem* EditorSubsystem = GetEditorSubsystem())
			{
				if (EditorSubsystem->IsEventCollectionPreviewPlaying(&Collection))
				{
					EditorSubsystem->StopEventCollectionPreview();
				}
				else
				{
					EditorSubsystem->PlayEventCollectionPreview(&Collection);
				}
			}
		}
	} // namespace AssetDefinitionsPrivate

	FLinearColor UAssetDefinition_SubsonicEventCollection::GetAssetColor() const
	{
 		if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
 		{
 			return SubsonicStyle->GetColor("SubsonicEventCollection.Color").ToFColorSRGB();
 		}
 
 		return FColor::White;
	}

	TSoftClassPtr<UObject> UAssetDefinition_SubsonicEventCollection::GetAssetClass() const
	{
		return USubsonicEventCollection::StaticClass();
	}

	TConstArrayView<FAssetCategoryPath> UAssetDefinition_SubsonicEventCollection::GetAssetCategories() const
	{
		static const auto Categories = 
			{
				FAssetCategoryPath(EAssetCategoryPaths::Audio, LOCTEXT("AssetSoundSubsonicSubMenu", "Experimental"))
			};
		return Categories;
	}

	EAssetCommandResult UAssetDefinition_SubsonicEventCollection::OpenAssets(const FAssetOpenArgs& OpenArgs) const
	{
		using namespace Editor;

		for (const FAssetData& AssetData : OpenArgs.Assets)
		{
			if (USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(AssetData.GetAsset()))
			{
				TSharedRef<FEventCollectionEditor> NewEditor = MakeShared<FEventCollectionEditor>();
				NewEditor->Init(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, *Collection);
			}
		}

		return EAssetCommandResult::Handled;
	}

	const FSlateBrush* UAssetDefinition_SubsonicEventCollection::GetThumbnailBrush(const FAssetData& InAssetData, const FName InClassName) const
	{
		if (const FSlateBrush* ClassBrush = AssetDefinitionsPrivate::GetClassBrush(InAssetData, InClassName, true /* bIsThumbnail */))
		{
			return ClassBrush;
		}

		return Super::GetThumbnailBrush(InAssetData, InClassName);
	}

	const FSlateBrush* UAssetDefinition_SubsonicEventCollection::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
	{
		if (const FSlateBrush* ClassBrush = AssetDefinitionsPrivate::GetClassBrush(InAssetData, InClassName))
		{
			return ClassBrush;
		}

		return Super::GetIconBrush(InAssetData, InClassName);
	}

	bool UAssetDefinition_SubsonicEventCollection::GetThumbnailActionOverlay(const FAssetData& InAssetData, FAssetActionThumbnailOverlayInfo& OutActionOverlayInfo) const
	{
		using namespace AssetDefinitionsPrivate;

		// The Content Browser asks once, as it makes the tile, so the tile keeps or lacks the button until it is made again.
		if (GetTaggedPreviewEventName(InAssetData).IsNone())
		{
			return false;
		}

		OutActionOverlayInfo.IsActionPlayingDelegate = FIsActionPlaying::CreateLambda([InAssetData]()
		{
			return IsPreviewPlaying(InAssetData);
		});

		auto OnToolTipTextLambda = [InAssetData]() -> FText
		{
			if (IsPreviewPlaying(InAssetData))
			{
				return LOCTEXT("Thumbnail_StopPreviewToolTip", "Stop the preview");
			}

			const FName EventName = GetPreviewEventName(InAssetData);
			if (EventName.IsNone())
			{
				return LOCTEXT("Thumbnail_NoPreviewEventToolTip", "This collection has no preview event. Choose one with Preview Event on the collection editor's toolbar.");
			}
			return FText::Format(LOCTEXT("Thumbnail_PlayPreviewToolTip", "Play the preview event, {0}"), FText::FromName(EventName));
		};

		auto OnClickedLambda = [InAssetData]() -> FReply
		{
			if (USubsonicEventCollection* Collection = Cast<USubsonicEventCollection>(InAssetData.GetAsset()))
			{
				TogglePreview(*Collection);
			}
			return FReply::Handled();
		};

		OutActionOverlayInfo.ActionButtonArgs = SButton::FArguments()
			.ToolTipText_Lambda(OnToolTipTextLambda)
			.OnClicked_Lambda(OnClickedLambda);

		return true;
	}

	EAssetCommandResult UAssetDefinition_SubsonicEventCollection::ActivateAssets(const FAssetActivateArgs& ActivateArgs) const
	{
		if (ActivateArgs.ActivationMethod == EAssetActivationMethod::Previewed)
		{
			if (USubsonicEventCollection* Collection = ActivateArgs.LoadFirstValid<USubsonicEventCollection>())
			{
				const Core::FSubsonicEventCollectionDefinition& Definition = Collection->GetDefinition();
				if (Definition.CanBrowserPreviewEvent(Definition.GetBrowserPreviewSettings().EventName))
				{
					AssetDefinitionsPrivate::TogglePreview(*Collection);
					return EAssetCommandResult::Handled;
				}
			}
		}

		return Super::ActivateAssets(ActivateArgs);
	}

	void UAssetDefinition_SubsonicEventCollection::GetAssetActionButtonExtensions(const FAssetData& InAssetData, TArray<FAssetButtonActionExtension>& OutExtensions) const
	{
		Super::GetAssetActionButtonExtensions(InAssetData, OutExtensions);
	}
} // namespace UE::Subsonic
#undef LOCTEXT_NAMESPACE // SubsonicEditor
