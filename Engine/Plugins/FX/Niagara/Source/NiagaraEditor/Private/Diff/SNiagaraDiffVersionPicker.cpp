// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/SNiagaraDiffVersionPicker.h"

#include "Diff/NiagaraDiffUtilities.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SNiagaraDiffVersionPicker"

void SNiagaraDiffVersionPicker::Construct(const FArguments& InArgs)
{
	ExposedVersion = InArgs._ExposedVersion;
	OnVersionPicked = InArgs._OnVersionPicked;

	FVersionItem ExposedVersionItem;
	for (const FNiagaraAssetVersion& Version : InArgs._Versions)
	{
		Versions.Add(MakeShared<FNiagaraAssetVersion>(Version));
		if (Version.VersionGuid == InArgs._InitialVersion)
		{
			SelectedVersion = Versions.Last();
		}
		if (Version.VersionGuid == ExposedVersion)
		{
			ExposedVersionItem = Versions.Last();
		}
	}
	if (!SelectedVersion.IsValid())
	{
		SelectedVersion = ExposedVersionItem;
	}
	if (!SelectedVersion.IsValid() && !Versions.IsEmpty())
	{
		SelectedVersion = Versions[0];
	}

	ChildSlot
	[
		SNew(SComboBox<FVersionItem>)
		.OptionsSource(&Versions)
		.InitiallySelectedItem(SelectedVersion)
		.OnGenerateWidget(this, &SNiagaraDiffVersionPicker::MakeVersionWidget)
		.OnSelectionChanged(this, &SNiagaraDiffVersionPicker::OnVersionSelected)
		.IsEnabled(Versions.Num() > 1)
		.ToolTipText(LOCTEXT("VersionTooltip", "Which version this side shows."))
		[
			SNew(STextBlock).Text(this, &SNiagaraDiffVersionPicker::GetSelectedVersionText)
		]
	];
}

FGuid SNiagaraDiffVersionPicker::GetVersion() const
{
	return SelectedVersion.IsValid() ? SelectedVersion->VersionGuid : FGuid();
}

FText SNiagaraDiffVersionPicker::GetVersionText(const FNiagaraAssetVersion& Version) const
{
	const FText VersionText = FText::FromString(UE::Niagara::Diff::GetAssetVersionText(Version));
	if (Version.VersionGuid == ExposedVersion)
	{
		return FText::Format(LOCTEXT("ExposedVersionFormat", "Version {0} (exposed)"), VersionText);
	}
	return FText::Format(LOCTEXT("VersionFormat", "Version {0}"), VersionText);
}

FText SNiagaraDiffVersionPicker::GetSelectedVersionText() const
{
	return SelectedVersion.IsValid() ? GetVersionText(*SelectedVersion) : FText();
}

TSharedRef<SWidget> SNiagaraDiffVersionPicker::MakeVersionWidget(FVersionItem Item) const
{
	return SNew(STextBlock).Text(GetVersionText(*Item));
}

void SNiagaraDiffVersionPicker::OnVersionSelected(FVersionItem Item, ESelectInfo::Type SelectInfo)
{
	if (Item.IsValid() && Item != SelectedVersion)
	{
		SelectedVersion = Item;
		OnVersionPicked.ExecuteIfBound(Item->VersionGuid);
	}
}

#undef LOCTEXT_NAMESPACE
