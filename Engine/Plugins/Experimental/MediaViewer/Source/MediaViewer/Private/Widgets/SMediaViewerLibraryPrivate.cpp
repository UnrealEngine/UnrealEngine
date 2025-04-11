// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMediaViewerLibraryPrivate.h"

#include "ImageViewers/ColorImageViewer.h"
#include "IMediaViewerModule.h"
#include "LevelEditor.h"
#include "Library/LevelEditorViewportGroup.h"
#include "Library/MediaTextureGroup.h"
#include "Library/MediaViewerLibrary.h"
#include "Library/MediaViewerLibraryGroup.h"
#include "Library/MediaViewerLibraryIni.h"
#include "Library/MediaViewerLibraryItem.h"
#include "Library/TextureRenderTarget2DGroup.h"
#include "MediaViewer.h"
#include "Misc/Optional.h"
#include "Widgets/MediaViewerDelegates.h"
#include "Widgets/SMediaViewer.h"
#include "Widgets/SMediaViewerLibrary.h"

#define LOCTEXT_NAMESPACE "SMediaViewerLibraryPrivate"

namespace UE::MediaViewer::Private
{
	constexpr int32 MaxHistoryEntries = 25;
	static const FGuid ColorGroupId = FGuid(0x27FDA3CE, 0x575E24CB, 0xE3717531, 0xCA9D2169);
}

namespace UE::MediaViewer::Private
{

SMediaViewerLibraryPrivate::SMediaViewerLibraryPrivate()
{
}

void SMediaViewerLibraryPrivate::PrivateRegisterAttributes(FSlateAttributeDescriptor::FInitializer&)
{
}

void SMediaViewerLibraryPrivate::Construct(const FArguments& InArgs, const TSharedPtr<FMediaViewerDelegates>& InDelegates)
{
	IMediaViewerLibraryWidget::FArgs Args;

	ChildSlot
	[
		SAssignNew(Library, SMediaViewerLibrary, Args)
	];

	if (!::UMediaViewerLibraryIni::Get().HasGroup(UE::MediaViewer::Private::ColorGroupId))
	{
		AddColors();
	}

	TSharedRef<FMediaViewerLibrary> LibraryImpl = GetLibrary();

	LibraryImpl->AddGroup(MakeShared<FMediaTextureGroup>(LibraryImpl));
	LibraryImpl->AddGroup(MakeShared<FTextureRenderTarget2DGroup>(LibraryImpl));
	LibraryImpl->AddGroup(MakeShared<FLevelEditorViewportGroup>(LibraryImpl));
}

TSharedRef<FMediaViewerLibrary> SMediaViewerLibraryPrivate::GetLibrary() const
{
	return Library->GetLibraryImpl();
}

void SMediaViewerLibraryPrivate::OnImageViewerOpened(const TSharedRef<FMediaImageViewer>& InImageViewer)
{
	TSharedRef<IMediaViewerLibrary> LibraryImpl = Library->GetLibrary();

	TSharedPtr<FMediaViewerLibraryGroup> HistoryGroup = LibraryImpl->GetGroup(LibraryImpl->GetHistoryGroupId());

	if (!HistoryGroup.IsValid())
	{
		return;
	}

	TSharedPtr<FMediaViewerLibraryItem> Item = LibraryImpl->GetItem(InImageViewer->GetInfo().Id);

	if (!Item.IsValid())
	{
		Item = InImageViewer->CreateLibraryItem();

		if (!Item.IsValid())
		{
			return;
		}

		TSharedPtr<FMediaViewerLibraryItem> ExistingItem = LibraryImpl->FindItemByValue(Item->GetItemType(), Item->GetStringValue());

		if (ExistingItem)
		{
			Item = ExistingItem;
			InImageViewer->UpdateId(ExistingItem->GetId());
		}
		else
		{
			LibraryImpl->AddItem(Item.ToSharedRef());
		}
	}

	HistoryGroup->RemoveItem(Item->GetId());

	HistoryGroup->AddItem(Item->GetId(), 0);

	while (HistoryGroup->GetItems().Num() > UE::MediaViewer::Private::MaxHistoryEntries)
	{
		HistoryGroup->RemoveItem(HistoryGroup->GetItems().Last());
	}

	Library->OnLibraryChanged(Library->GetLibrary(), IMediaViewerLibrary::EChangeType::ItemGroupChanged);
}

void SMediaViewerLibraryPrivate::AddColors()
{
	TSharedRef<IMediaViewerLibrary> LibraryImpl = Library->GetLibrary();
	TSharedPtr<FMediaViewerLibraryGroup> ColorGroup = LibraryImpl->GetGroup(UE::MediaViewer::Private::ColorGroupId);

	if (!ColorGroup.IsValid())
	{
		ColorGroup = MakeShared<FMediaViewerLibraryGroup>(
			UE::MediaViewer::Private::ColorGroupId,
			LOCTEXT("Colors", "Colors"),
			LOCTEXT("ColorsToolTip", "A set of colors"),
			/* Dynamic */ false
		);

		LibraryImpl->AddGroup(ColorGroup.ToSharedRef());
	}
	
	static TSharedRef<FColorImageViewer::FItem> ColorItems[5] = {
		MakeShared<FColorImageViewer::FItem>(FGuid::Combine(UE::MediaViewer::Private::ColorGroupId, FGuid(0, 0, 0, 1)),
			INVTEXT("Red"), INVTEXT("It's Red!"), FLinearColor::Red),

		MakeShared<FColorImageViewer::FItem>(FGuid::Combine(UE::MediaViewer::Private::ColorGroupId, FGuid(0, 0, 0, 2)),
			INVTEXT("Green"), INVTEXT("It's Green!"), FLinearColor::Green),

		MakeShared<FColorImageViewer::FItem>(FGuid::Combine(UE::MediaViewer::Private::ColorGroupId, FGuid(0, 0, 0, 3)),
			INVTEXT("Blue"), INVTEXT("It's Blue!"), FLinearColor::Blue),

		MakeShared<FColorImageViewer::FItem>(FGuid::Combine(UE::MediaViewer::Private::ColorGroupId, FGuid(0, 0, 0, 4)),
			INVTEXT("White"), INVTEXT("It's White!"), FLinearColor::White),

		MakeShared<FColorImageViewer::FItem>(FGuid::Combine(UE::MediaViewer::Private::ColorGroupId, FGuid(0, 0, 0, 5)),
			INVTEXT("Black"), INVTEXT("It's Black!"), FLinearColor::Black)
	};

	while (!ColorGroup->GetItems().IsEmpty())
	{
		ColorGroup->RemoveItem(ColorGroup->GetItems()[0]);
	}

	ColorGroup->AddItem(ColorItems[0]->GetId());
	ColorGroup->AddItem(ColorItems[1]->GetId());
	ColorGroup->AddItem(ColorItems[2]->GetId());
	ColorGroup->AddItem(ColorItems[3]->GetId());
	ColorGroup->AddItem(ColorItems[4]->GetId());

	for (const TSharedRef<FColorImageViewer::FItem>& ColorItem : ColorItems)
	{
		if (!LibraryImpl->GetItem(ColorItem->GetId()))
		{
			LibraryImpl->AddItem(ColorItem);
		}
	}
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
