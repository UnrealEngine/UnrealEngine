// Copyright Epic Games, Inc. All Rights Reserved.


#include "SlateIMWindowRoot.h"

#include "Framework/Application/SlateApplication.h"

FSlateIMWindowRoot::FSlateIMWindowRoot(TSharedRef<SWindow> Window)
	: RootWindow(Window)
{}

FSlateIMWindowRoot::~FSlateIMWindowRoot()
{
	if (RootWindow.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().RequestDestroyWindow(RootWindow.Pin().ToSharedRef());
		RootWindow = nullptr;
	}
}

void FSlateIMWindowRoot::UpdateRoot(const FStringView& Title, FVector2f Offset, FVector2f Size)
{
	if (TSharedPtr<SWindow> RootWindowPin = RootWindow.Pin())
	{
		FText NewWindowTitle = FText::FromStringView(Title);
		if (!RootWindowPin->GetTitle().IdenticalTo(NewWindowTitle))
		{
			RootWindowPin->SetTitle(NewWindowTitle);
		}
	}
}

void FSlateIMWindowRoot::UpdateChild(TSharedRef<SWidget> Child, const FSlateIMSlotData& AlignmentData)
{
	check(RootWindow != Child);

	RootWindow.Pin()->SetContent(Child);
}

bool FSlateIMWindowRoot::IsVisible() const
{
	return RootWindow.IsValid();
}
