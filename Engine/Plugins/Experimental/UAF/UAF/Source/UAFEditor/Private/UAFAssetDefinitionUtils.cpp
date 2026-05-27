// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAssetDefinitionUtils.h"

#include "AnimNextRigVMAsset.h"
#include "Diff/SUAFDiff.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "UAFAssetDefinitionUtils"

namespace UE::UAF::Editor
{

EAssetCommandResult PerformUAFAssetDiff(const FAssetDiffArgs& DiffArgs, const FText& AssetTypeDisplayName)
{
	UUAFRigVMAsset* OldAsset = Cast<UUAFRigVMAsset>(DiffArgs.OldAsset);
	UUAFRigVMAsset* NewAsset = Cast<UUAFRigVMAsset>(DiffArgs.NewAsset);
	if (OldAsset == nullptr && NewAsset == nullptr)
	{
		return EAssetCommandResult::Unhandled;
	}

	const bool bIsSingleAsset = !NewAsset || !OldAsset || (NewAsset->GetName() == OldAsset->GetName());

	FText WindowTitle = FText::Format(LOCTEXT("UAFAssetDiffTitleNoName", "{0} Diff"), AssetTypeDisplayName);
	if (bIsSingleAsset)
	{
		const FString AssetName = NewAsset ? NewAsset->GetName() : OldAsset->GetName();
		WindowTitle = FText::Format(LOCTEXT("UAFAssetDiffTitle", "{0} - {1} Diff"), FText::FromString(AssetName), AssetTypeDisplayName);
	}

	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(WindowTitle)
		.ClientSize(FVector2f(1000.f, 800.f));

	Window->SetContent
	(
		SNew(SUAFDiff)
		.AssetOld(OldAsset)
		.AssetNew(NewAsset)
		.OldRevision(DiffArgs.OldRevision)
		.NewRevision(DiffArgs.NewRevision)
		.ShowAssetNames(!bIsSingleAsset)
	);

	const TSharedPtr<SWindow> ActiveModal = FSlateApplication::Get().GetActiveModalWindow();
	if (ActiveModal.IsValid())
	{
		FSlateApplication::Get().AddWindowAsNativeChild(Window, ActiveModal.ToSharedRef());
	}
	else
	{
		FSlateApplication::Get().AddWindow(Window);
	}
	return EAssetCommandResult::Handled;
}

}

#undef LOCTEXT_NAMESPACE
