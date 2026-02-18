// Copyright Epic Games, Inc. All Rights Reserved.

#include "UIFrameworkCustomButtonWidget.h"

#include "CommonInputSubsystem.h"
#include "Components/ButtonSlot.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"

UUIFrameworkCustomButtonWidget::UUIFrameworkCustomButtonWidget()
{
	DefaultContentWidgetClass = FSoftObjectPath(TEXT("/Game/Valkyrie/UMG/UEFN_Custom_Button_Default_Content.UEFN_Custom_Button_Default_Content_C"));
#if WITH_EDITOR
	SetDisplayLabel("Custom Button");
#endif
}

TSharedRef<SWidget> UUIFrameworkCustomButtonWidget::RebuildWidget()
{
	TSharedRef<SWidget> Widget = Super::RebuildWidget();

	OnClicked.AddUniqueDynamic(this, &UUIFrameworkCustomButtonWidget::HandleButtonClick);
	
	OnHovered.AddUniqueDynamic(this, &UUIFrameworkCustomButtonWidget::HandleButtonHover);
	OnUnhovered.AddUniqueDynamic(this, &UUIFrameworkCustomButtonWidget::HandleButtonUnhover);
	
	OnTouchLongPress.BindUObject(this, &UUIFrameworkCustomButtonWidget::HandleButtonHighlight);
	OnTouchEnded.BindUObject(this, &UUIFrameworkCustomButtonWidget::HandleButtonUnhighlight);
	
	AsyncLoadDefaultWidgetClass();
	
	return Widget;
}

void UUIFrameworkCustomButtonWidget::LocalCreateDefaultUMGWidget()
{
	if (UClass* Class = DefaultContentWidgetClass.Get())
	{
		if (LocalDefaultUMGWidget && LocalDefaultUMGWidget->GetClass() != Class)
		{
			LocalDefaultUMGWidget->RemoveFromParent();
			LocalDefaultUMGWidget = nullptr;
		}

		if (!LocalDefaultUMGWidget)
		{
			if (Class->IsChildOf(UUserWidget::StaticClass()))
			{
				LocalDefaultUMGWidget = CreateWidget(this, Class);
			}
			else
			{
				check(Class->IsChildOf(UWidget::StaticClass()));
				LocalDefaultUMGWidget = NewObject<UWidget>(this, Class, FName(), RF_Transient);
			}
			
			UPanelSlot* PanelSlot = GetContentSlot();
			if (!IsValid( PanelSlot ) || PanelSlot->GetContent() == nullptr)
			{
				SetContent(LocalDefaultUMGWidget);
				
				if (UButtonSlot* ButtonSlot = Cast<UButtonSlot>(LocalDefaultUMGWidget->Slot))
				{
					ButtonSlot->SetPadding(FMargin());
					ButtonSlot->SetHorizontalAlignment(EHorizontalAlignment::HAlign_Fill);
					ButtonSlot->SetVerticalAlignment(EVerticalAlignment::VAlign_Fill);
				}
			}
		}
	}
}

TSharedPtr<FStreamableHandle> UUIFrameworkCustomButtonWidget::AsyncLoadDefaultWidgetClass()
{
	if (WidgetClassStreamableHandle.IsValid())
	{
		// Check that we're loading the correct class
		TArray<FSoftObjectPath> LoadingWidgets;
		constexpr bool bIncludeChildHandles = false;
		WidgetClassStreamableHandle->GetRequestedAssets(LoadingWidgets, bIncludeChildHandles);
		if (LoadingWidgets.Contains(DefaultContentWidgetClass.ToSoftObjectPath()))
		{
			return WidgetClassStreamableHandle;
		}

		// WidgetClass changed while we were loading
		WidgetClassStreamableHandle->CancelHandle();
		WidgetClassStreamableHandle.Reset();
	}
	
	TWeakObjectPtr<ThisClass> WeakSelf = this;
	WidgetClassStreamableHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
		DefaultContentWidgetClass.ToSoftObjectPath()
		, [WeakSelf]()
		{
			if (ThisClass* StrongSelf = WeakSelf.Get())
			{
				StrongSelf->LocalCreateDefaultUMGWidget();
				StrongSelf->WidgetClassStreamableHandle.Reset();
			}
		}
	, FStreamableManager::AsyncLoadHighPriority, false, false, TEXT("UUIFrameworkCustomButtonWidget::WidgetClass"));

	return WidgetClassStreamableHandle;
}

void UUIFrameworkCustomButtonWidget::HandleButtonClick()
{
	if (OnButtonClicked.IsBound())
	{
		OnButtonClicked.Broadcast();
	}
}

void UUIFrameworkCustomButtonWidget::HandleButtonHighlight()
{
	if (OnButtonHighlight.IsBound())
	{
		OnButtonHighlight.Broadcast();
	}
}

void UUIFrameworkCustomButtonWidget::HandleButtonUnhighlight()
{
	if (OnButtonUnhighlight.IsBound())
	{
		OnButtonUnhighlight.Broadcast();
	}
}

void UUIFrameworkCustomButtonWidget::HandleButtonHover()
{
	if (const APlayerController* PlayerController = GetOwningPlayer())
	{
		if (const UCommonInputSubsystem* CommonInputSubsystem = UCommonInputSubsystem::Get(PlayerController->GetLocalPlayer()))
		{
			if (CommonInputSubsystem->GetCurrentInputType() == ECommonInputType::Touch)
			{
				return;
			}
		}
	}
	
	HandleButtonHighlight();
}

void UUIFrameworkCustomButtonWidget::HandleButtonUnhover()
{
	if (const APlayerController* PlayerController = GetOwningPlayer())
	{
		if (const UCommonInputSubsystem* CommonInputSubsystem = UCommonInputSubsystem::Get(PlayerController->GetLocalPlayer()))
		{
			if (CommonInputSubsystem->GetCurrentInputType() == ECommonInputType::Touch)
			{
				return;
			}
		}
	}
	
	HandleButtonUnhighlight();
}
