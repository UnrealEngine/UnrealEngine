// Copyright Epic Games, Inc. All Rights Reserved.

#include "SAssemblyMetadataLink.h"

#include "Algo/Contains.h"
#include "Algo/Find.h"
#include "CineAssembly.h"
#include "CineAssemblySchema.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SAssemblyMetadataLink"

void SAssemblyMetadataLink::Construct(const FArguments& InArgs, UCineAssembly* InAssembly, FGuid InAssetID)
{
	// The widget requires a valid input assembly to be operational
	if (!ensure(InAssembly))
	{
		return;
	}

	// Asset Mode should not provide an unlinked value widget
	ensure(InArgs._UnlinkedValueWidget.Widget == SNullWidget::NullWidget);

	WeakAssembly = InAssembly;
	AssociatedAssetID = InAssetID;
	bIsAssetMode = true;

	if (const FAssemblyAssociatedAssetDesc* AssetDesc = Algo::FindBy(InAssembly->AssociatedAssets, AssociatedAssetID, &FAssemblyAssociatedAssetDesc::AssetID))
	{
		CachedAssetClass = AssetDesc->AssetClass.Get();
	}

	ConstructInternal(InArgs);
}

void SAssemblyMetadataLink::Construct(const FArguments& InArgs, UCineAssembly* InAssembly, const FString& InMetadataKey)
{
	// The widget requires a valid input assembly to be operational
	if (!ensure(InAssembly))
	{
		return;
	}

	WeakAssembly = InAssembly;
	MetadataKey = InMetadataKey;
	bIsAssetMode = false;

	if (const UCineAssemblySchema* Schema = GetSchema())
	{
		if (const FAssemblyMetadataDesc* MetadataDesc = Algo::FindBy(Schema->AssemblyMetadata, MetadataKey, &FAssemblyMetadataDesc::Key))
		{
			switch(MetadataDesc->Type)
			{
			case ECineAssemblyMetadataType::AssetPath:
				CachedAssetClass = MetadataDesc->AssetClass.ResolveClass();
				break;
			default:
				// For all other metadata types, the AssetClass is not used to filter out associated assets that are compatible for linking
				CachedAssetClass = nullptr;
				break;
			}
		}
	}

	ConstructInternal(InArgs);
}

void SAssemblyMetadataLink::ConstructInternal(const FArguments& InArgs)
{
	const bool bHasValueWidget = InArgs._UnlinkedValueWidget.Widget != SNullWidget::NullWidget;

	TSharedRef<SHorizontalBox> Content = SNew(SHorizontalBox);

	constexpr int32 UnlinkedWidgetIndex = 0;
	constexpr int32 LinkedWidgetIndex = 1;

	if (bHasValueWidget && !bIsAssetMode)
	{
		Content->AddSlot()
			.FillWidth(1.0f)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SWidgetSwitcher)
					.WidgetIndex_Lambda([this]() { return HasAnyLink() ? LinkedWidgetIndex : UnlinkedWidgetIndex; })

				+ SWidgetSwitcher::Slot()
					[
						InArgs._UnlinkedValueWidget.Widget
					]

				+ SWidgetSwitcher::Slot()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
							.Text(this, &SAssemblyMetadataLink::GetLinkedAssetName)
							.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
			];
	}

	Content->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SComboButton)
				.HasDownArrow(false)
				.ContentPadding(FMargin(2.0f))
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
				.ToolTipText(bIsAssetMode
					? LOCTEXT("AssetModeLinkTooltip", "Link this asset to a metadata field so it is auto-populated when the assembly is created")
					: LOCTEXT("FieldModeLinkTooltip", "Link to an associated asset so this field is auto-populated when the assembly is created"))
				.Visibility(this, &SAssemblyMetadataLink::GetLinkButtonVisibility)
				.OnGetMenuContent(this, &SAssemblyMetadataLink::BuildMenuContent)
				.ButtonContent()
				[
					SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Link"))
						.ColorAndOpacity(this, &SAssemblyMetadataLink::GetLinkButtonColor)
				]
		];

	ChildSlot
	[
		Content
	];
}

TSharedRef<SWidget> SAssemblyMetadataLink::BuildMenuContent()
{
	UCineAssembly* Assembly = WeakAssembly.Get();
	const UCineAssemblySchema* Schema = GetSchema();
	if (!Assembly || !Schema)
	{
		return SNullWidget::NullWidget;
	}

	constexpr bool bCloseAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bCloseAfterMenuSelection, nullptr);

	if (bIsAssetMode)
	{
		// Asset Mode: list compatible metadata fields as checkboxes (an associated asset can be linked to multiple metadata fields)
		for (const FAssemblyMetadataDesc& MetadataDesc : Schema->AssemblyMetadata)
		{
			if (!IsMetadataDescCompatible(MetadataDesc))
			{
				continue;
			}

			const FText Tooltip = IsAssetLinked(MetadataDesc.Key, AssociatedAssetID)
				? FText::Format(LOCTEXT("UnlinkMetaTooltip", "Unlink from the '{0}' metadata field"), FText::FromString(MetadataDesc.Key))
				: FText::Format(LOCTEXT("LinkMetaTooltip", "Link to the '{0}' metadata field"), FText::FromString(MetadataDesc.Key));

			MenuBuilder.AddMenuEntry(
				FText::FromString(MetadataDesc.Key),
				Tooltip,
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SAssemblyMetadataLink::ToggleMetadataLink, MetadataDesc.Key, AssociatedAssetID),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SAssemblyMetadataLink::IsAssetLinked, MetadataDesc.Key, AssociatedAssetID)
				),
				NAME_None,
				EUserInterfaceActionType::Check
			);
		}
	}
	else if (IsMetadataKeyValid())
	{
		// Metadata Mode: list compatible associated assets as radio buttons (a metadata field can only be linked to one associated asset)
		for (const FAssemblyAssociatedAssetDesc& AssetDesc : Assembly->AssociatedAssets)
		{
			if (!IsAssetClassCompatible(AssetDesc.AssetClass.Get(), CachedAssetClass.Get()))
			{
				continue;
			}

			const FText Tooltip = IsAssetLinked(MetadataKey, AssetDesc.AssetID)
				? FText::Format(LOCTEXT("UnlinkAssetTooltip", "Unlink from '{0}'"), FText::FromString(AssetDesc.AssetName.Template))
				: FText::Format(LOCTEXT("LinkAssetTooltip", "Link to '{0}'"), FText::FromString(AssetDesc.AssetName.Template));

			MenuBuilder.AddMenuEntry(
				FText::FromString(AssetDesc.AssetName.Template),
				Tooltip,
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SAssemblyMetadataLink::ToggleMetadataLink, MetadataKey, AssetDesc.AssetID),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SAssemblyMetadataLink::IsAssetLinked, MetadataKey, AssetDesc.AssetID)
				),
				NAME_None,
				EUserInterfaceActionType::RadioButton
			);
		}
	}

	return MenuBuilder.MakeWidget();
}

void SAssemblyMetadataLink::ToggleMetadataLink(FString InMetadataKey, FGuid InAssetID)
{
	if (UCineAssembly* Assembly = WeakAssembly.Get())
	{
		Assembly->Modify();
		if (IsAssetLinked(InMetadataKey, InAssetID))
		{
			Assembly->MetadataLinks.Remove(InMetadataKey);
		}
		else
		{
			Assembly->MetadataLinks.Add(InMetadataKey, InAssetID);
		}
	}
}

bool SAssemblyMetadataLink::IsAssetLinked(FString InMetadataKey, FGuid InAssetID) const
{
	if (UCineAssembly* Assembly = WeakAssembly.Get())
	{
		const FGuid* LinkedID = Assembly->MetadataLinks.Find(InMetadataKey);
		return LinkedID && *LinkedID == InAssetID;
	}
	return false;
}

bool SAssemblyMetadataLink::HasAnyLink() const
{
	UCineAssembly* Assembly = WeakAssembly.Get();
	if (!Assembly)
	{
		return false;
	}

	if (bIsAssetMode)
	{
		// Check if any metadata key in the map points to this asset
		for (const TPair<FString, FGuid>& MetadataLink : Assembly->MetadataLinks)
		{
			if (MetadataLink.Value == AssociatedAssetID)
			{
				return true;
			}
		}
		return false;
	}
	else if (IsMetadataKeyValid())
	{
		return Assembly->MetadataLinks.Contains(MetadataKey);
	}

	return false;
}

EVisibility SAssemblyMetadataLink::GetLinkButtonVisibility() const
{
	UCineAssembly* Assembly = WeakAssembly.Get();
	const UCineAssemblySchema* Schema = GetSchema();
	if (!Assembly || !Schema)
	{
		return EVisibility::Collapsed;
	}

	if (bIsAssetMode)
	{
		// Visible if there are any compatible metadata fields
		const bool bHasCompatibleField = Schema->AssemblyMetadata.ContainsByPredicate([this](const FAssemblyMetadataDesc& MetadataDesc) { return IsMetadataDescCompatible(MetadataDesc); });
		return bHasCompatibleField ? EVisibility::Visible : EVisibility::Collapsed;
	}
	else
	{
		if (!IsMetadataKeyValid())
		{
			return EVisibility::Collapsed;
		}

		const bool bHasCompatibleAsset = Assembly->AssociatedAssets.ContainsByPredicate([this](const FAssemblyAssociatedAssetDesc& AssetDesc) { return IsAssetClassCompatible(AssetDesc.AssetClass.Get(), CachedAssetClass.Get()); });
		return bHasCompatibleAsset ? EVisibility::Visible : EVisibility::Collapsed;
	}
}

FSlateColor SAssemblyMetadataLink::GetLinkButtonColor() const
{
	return HasAnyLink() ? FStyleColors::White : FSlateColor::UseSubduedForeground();
}

FText SAssemblyMetadataLink::GetLinkedAssetName() const
{
	if (bIsAssetMode)
	{
		// In Asset Mode, there is no extra unlinked/linked slot to display any text for
		return FText::GetEmpty();
	}

	if (!IsMetadataKeyValid())
	{
		return FText::GetEmpty();
	}

	if (UCineAssembly* Assembly = WeakAssembly.Get())
	{
		// In Metadata Mode, show the linked asset's template name
		if (const FGuid* LinkedID = Assembly->MetadataLinks.Find(MetadataKey))
		{
			if (const FAssemblyAssociatedAssetDesc* AssetDesc = Algo::FindBy(Assembly->AssociatedAssets, *LinkedID, &FAssemblyAssociatedAssetDesc::AssetID))
			{
				return FText::FromString(AssetDesc->AssetName.Template);
			}
		}

		return LOCTEXT("LinkedAssetNotFound", "(Linked asset not found)");
	}

	return FText::GetEmpty();
}

const UCineAssemblySchema* SAssemblyMetadataLink::GetSchema() const
{
	UCineAssembly* Assembly = WeakAssembly.Get();
	if (!Assembly)
	{
		return nullptr;
	}

	// Try the outer chain first (for template sequences owned by schemas), then fall back to GetSchema()
	if (const UCineAssemblySchema* Schema = Assembly->GetTypedOuter<UCineAssemblySchema>())
	{
		return Schema;
	}
	return Assembly->GetSchema();
}

bool SAssemblyMetadataLink::IsMetadataKeyValid() const
{
	if (bIsAssetMode)
	{
		return false;
	}

	const UCineAssemblySchema* Schema = GetSchema();
	if (!Schema)
	{
		return false;
	}
	return Algo::ContainsBy(Schema->AssemblyMetadata, MetadataKey, &FAssemblyMetadataDesc::Key);
}

bool SAssemblyMetadataLink::IsAssetClassCompatible(const UClass* InAssetClass, const UClass* InFilterClass) const
{
	if (!InFilterClass)
	{
		return true;
	}
	return InAssetClass && InAssetClass->IsChildOf(InFilterClass);
}

bool SAssemblyMetadataLink::IsMetadataDescCompatible(const FAssemblyMetadataDesc& InMetadataDesc) const
{
	switch(InMetadataDesc.Type)
	{
	case ECineAssemblyMetadataType::String:
		return true;

	case ECineAssemblyMetadataType::AssetPath:
		return IsAssetClassCompatible(CachedAssetClass.Get(), InMetadataDesc.AssetClass.ResolveClass());

	case ECineAssemblyMetadataType::Bool:
	case ECineAssemblyMetadataType::Integer:
	case ECineAssemblyMetadataType::Float:
	case ECineAssemblyMetadataType::CineAssembly:
		return false;

	default:
		checkNoEntry();
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
