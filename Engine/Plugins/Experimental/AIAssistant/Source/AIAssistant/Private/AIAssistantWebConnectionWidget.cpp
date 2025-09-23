// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistantWebConnectionWidget.h"

#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Styling/StyleColors.h"
#include "Interfaces/IHttpResponse.h"


#define LOCTEXT_NAMESPACE "SAIAssistantWebConnectionWidget"


//
// SAIAssistantWebConnectionWidget
//


void SAIAssistantWebConnectionWidget::Construct(const FArguments& InArgs)
{
	ConnectionTestURL = InArgs._ConnectionTestURL;
	ConnectionTimeoutSeconds = InArgs._ConnectionTimeoutSeconds;
	OnConnectedDelegate = InArgs._OnConnected;
	OnDisconnectedDelegate = InArgs._OnDisconnected;
	OnReconnectingDelegate = InArgs._OnReconnecting;
	
	
	ChildSlot
	[
		SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(8.0f)
			[
				SNew(SVerticalBox)
					+ SVerticalBox::Slot()
						.VAlign(VAlign_Center)
						.FillHeight(1.0f)
						[
							SNew(SBorder)
								.Clipping(EWidgetClipping::ClipToBounds)
								.BorderImage(FAppStyle::GetBrush("HomeScreen.NoInternet.Border"))
								.Padding(16.0f)
								.Visibility_Lambda([this]() -> EVisibility
									{
										return (ConnectionState == EConnectionState::Connected ? EVisibility::Collapsed : EVisibility::Visible);
									})
								[
									SNew(SVerticalBox)
										+ SVerticalBox::Slot()
											.AutoHeight()
											.Padding(0.0f, 0.0f, 0.0f, 16.0f)
											.HAlign(HAlign_Left)
											[
												SNew(SBox)
													.WidthOverride(24.0f)
													.HeightOverride(24.0f)
													[
														SNew(SWidgetSwitcher)
															.WidgetIndex_Lambda([this]() -> int32
																{
																	return (ConnectionState == EConnectionState::Reconnecting ? 1 : 0);
																})
															+ SWidgetSwitcher::Slot()
																[
																	SNew(SImage)
																		.Image(FAppStyle::GetBrush("HomeScreen.NoInternet.Icon"))
																]
															+ SWidgetSwitcher::Slot()
																[
																	SNew(SCircularThrobber)
																		.NumPieces(8)
																		.Period(1.2f)
																		.Radius(12.0f)
																]
													]
											]
											+ SVerticalBox::Slot()
												.FillHeight(0.5f)
												.Padding(0.0f, 0.0f, 0.0f, 16.0f)
												[
													SNew(STextBlock)
														.Font(FAppStyle::GetFontStyle("BoldFont"))
														.Text(InArgs._WhenDisconnectedMessage)
														.ColorAndOpacity(FStyleColors::White)
												]
											+ SVerticalBox::Slot()
												.FillHeight(1.0f)
												[
													SNew(SButton)
														.HAlign(HAlign_Center)
														.ButtonStyle(FAppStyle::Get(), "HomeScreen.MyFolderButton")
														.Text(LOCTEXT("WebConnection", "Reconnect"))
														.IsEnabled_Lambda([this]() -> bool
															{
																return (ConnectionState == EConnectionState::Disconnected);
															})
														.OnClicked_Lambda([this]() -> FReply
															{
																AttemptConnection();
																
																return FReply::Handled();
															})
												]
								]
						]
			]
	];
}


bool SAIAssistantWebConnectionWidget::IsConnected() const
{
	return (ConnectionState == EConnectionState::Connected);
}


void SAIAssistantWebConnectionWidget::ForceDisconnection()
{
	FScopeLock Lock(&ConnectionCompleteMutex);

	
	if (ConnectionTimeoutTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ConnectionTimeoutTicker);
		ConnectionTimeoutTicker.Reset();
	}
	
	if (ConnectionHttpRequest.IsValid())
	{
		ConnectionHttpRequest->CancelRequest();
	}

	ConnectionHttpRequest.Reset();

	
	ConnectionState = EConnectionState::Disconnected;

	OnDisconnectedDelegate.ExecuteIfBound();
}


void SAIAssistantWebConnectionWidget::AttemptConnection()
{
	check(!ConnectionTestURL.IsEmpty());
	
	if (ConnectionState != EConnectionState::Disconnected)
	{
		return;	
	}

	ConnectionState = EConnectionState::Reconnecting;

	
	ConnectionHttpRequest = FHttpModule::Get().CreateRequest().ToSharedPtr();
	ConnectionHttpRequest->SetURL(ConnectionTestURL);
	ConnectionHttpRequest->SetVerb("GET");
	ConnectionHttpRequest->OnProcessRequestComplete().BindSP(this, &SAIAssistantWebConnectionWidget::ReceiveConnectionComplete);
	ConnectionHttpRequest->ProcessRequest();

	
	// Use a ticker for timeouts, as SetTimeout() often never actually times out.
	ConnectionTimeoutTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateSP(this, &SAIAssistantWebConnectionWidget::ReceiveConnectionTimeout),
		ConnectionTimeoutSeconds);

	
	OnReconnectingDelegate.ExecuteIfBound();
}


void SAIAssistantWebConnectionWidget::ReceiveConnectionComplete(FHttpRequestPtr, FHttpResponsePtr HttpResponse, bool bSucceeded)
{
	FScopeLock Lock(&ConnectionCompleteMutex);

	
	if (ConnectionTimeoutTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ConnectionTimeoutTicker);
		ConnectionTimeoutTicker.Reset();
	}
	
	ConnectionHttpRequest.Reset();

	
	if (bSucceeded && HttpResponse.IsValid() && HttpResponse->GetResponseCode() >= 200 && HttpResponse->GetResponseCode() < 400)
	{
		ConnectionState = EConnectionState::Connected;
		
		OnConnectedDelegate.ExecuteIfBound();
	}
	else
	{
		ConnectionState = EConnectionState::Disconnected;

		OnDisconnectedDelegate.ExecuteIfBound();
	}
}


bool SAIAssistantWebConnectionWidget::ReceiveConnectionTimeout(float DeltaTime)
{
	ForceDisconnection();

	return false;
}


#undef LOCTEXT_NAMESPACE
