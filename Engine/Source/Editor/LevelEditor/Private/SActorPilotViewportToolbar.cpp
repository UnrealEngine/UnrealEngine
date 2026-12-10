// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SActorPilotViewportToolbar.h"

#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxDefs.h"
#include "Layout/Margin.h"
#include "Layout/Visibility.h"
#include "LevelEditorViewport.h"
#include "LevelViewportActions.h"
#include "Misc/Attribute.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SActorPilotViewportToolbar"

void SActorPilotViewportToolbar::Construct(const FArguments& InArgs)
{
	SViewportToolBar::Construct(SViewportToolBar::FArguments());

	Viewport = InArgs._Viewport;

	FLevelViewportCommands& ViewportCommands = FLevelViewportCommands::Get();

	TSharedPtr<const FUICommandList> CommandList = InArgs._Viewport->GetCommandList();
	FSlimHorizontalToolBarBuilder ToolbarBuilder(CommandList, FMultiBoxCustomization::None);

	// Use a custom style
	FName ToolBarStyle = "EditorViewportToolBar";
	ToolbarBuilder.SetStyle(&FAppStyle::Get(), ToolBarStyle);
	ToolbarBuilder.SetIsFocusable(false);

	ToolbarBuilder.BeginSection("ActorPilot");
	{
		ToolbarBuilder.BeginBlockGroup();
		{
			static const FName PilotedActorName = "PilotedActor";
			ToolbarBuilder.AddToolBarButton(
				ViewportCommands.SelectPilotedActor,
				NAME_None,
				TAttribute<FText>::Create([this]()
					{
						return GetActiveText();
					}),
				TAttribute<FText>(),
				FSlateIcon(FAppStyle::Get().GetStyleSetName(), "LevelViewport.PilotSelectedActor"),
				PilotedActorName);
	
			static const FName EjectActorPilotName = "EjectActorPilot";
			ToolbarBuilder.AddToolBarButton(
				ViewportCommands.EjectActorPilot,
				NAME_None,
				FText::GetEmpty(),
				TAttribute<FText>(),
				TAttribute<FSlateIcon>(),
				EjectActorPilotName);
		
			static FName ToggleActorPilotCameraViewName = "ToggleActorPilotCameraView";
			ToolbarBuilder.AddToolBarButton(
				ViewportCommands.ToggleActorPilotCameraView,
				NAME_None,
				FText::GetEmpty(),
				TAttribute<FText>(),
				TAttribute<FSlateIcon>(),
				ToggleActorPilotCameraViewName);
		}
		ToolbarBuilder.EndBlockGroup();
	}
	ToolbarBuilder.EndSection();

	ChildSlot
	[
		SNew( SBorder )
		.BorderImage( FAppStyle::GetBrush("NoBorder") )
		.Padding(FMargin(4.f, 0.f))
		[
			ToolbarBuilder.MakeWidget()
		]
	];
}

FText SActorPilotViewportToolbar::GetActiveText() const
{
	const TSharedPtr<SLevelViewport> ViewportPtr = Viewport.Pin();
	if (!ViewportPtr.IsValid())
	{
		return FText();
	}

	const FLevelEditorViewportClient& Client = ViewportPtr->GetLevelViewportClient();

	const FText PilotText = LOCTEXT("ActiveText_Item", "Pilot Item: {0} ");
	if (const AActor* Pilot = Client.GetActiveActorLock().Get())
	{
		return FText::Format(PilotText, FText::FromString(Pilot->GetActorLabel()));
	}
	else if (FTypedElementHandle Element = Client.GetActiveElementLock())
	{
		UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
		ITypedElementObjectInterface* ObjectInterface = Registry ? Registry->GetElementInterface<ITypedElementObjectInterface>(Element) : nullptr;
		const UObject* PilotObject = ObjectInterface ? ObjectInterface->GetObject(Element) : nullptr;
		if (PilotObject)
		{
			return FText::Format(PilotText, FText::FromName(PilotObject->GetFName()));
		}
		return LOCTEXT("ActiveText_UnknownItem", "Pilot Item: Unknown ");
	}

	return FText();
}

EVisibility SActorPilotViewportToolbar::GetLockedTextVisibility() const
{
	const TSharedPtr<SLevelViewport> ViewportPtr = Viewport.Pin();
	if (!ViewportPtr.IsValid())
	{
		return EVisibility::Collapsed;
	}

	const FTypedElementHandle Pilot = ViewportPtr->GetLevelViewportClient().GetActiveElementLock();
	if (!Pilot)
	{
		return EVisibility::Collapsed;
	}

	UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance();
	TTypedElement<ITypedElementWorldInterface> PilotWorldElement = ensure(Registry)
		? Registry->GetElement<ITypedElementWorldInterface>(Pilot)
		: TTypedElement<ITypedElementWorldInterface>();

	const bool bIsPilotMovable = PilotWorldElement && PilotWorldElement.CanMoveElement(ETypedElementWorldType::Editor);
	return bIsPilotMovable ? EVisibility::Collapsed : EVisibility::Visible;
}

#undef LOCTEXT_NAMESPACE
