// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once


#include "Widgets/SCompoundWidget.h"
#include "HttpModule.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"


class SAIAssistantWebConnectionWidget :
	public SCompoundWidget
{
public:


	DECLARE_DELEGATE(FOnConnected);
	DECLARE_DELEGATE(FOnDisconnected);
	DECLARE_DELEGATE(FOnReconnecting);

	
	SLATE_BEGIN_ARGS(SAIAssistantWebConnectionWidget) :
		_ConnectionTestURL("https://www.google.com/generate_204"),
		_WhenDisconnectedMessage(FText::FromString("No Internet Connection")),
		_ConnectionTimeoutSeconds(10.0f)
		{
		}
		SLATE_ARGUMENT(FString, ConnectionTestURL)
		SLATE_ARGUMENT(FText, WhenDisconnectedMessage)
		SLATE_ARGUMENT(float, ConnectionTimeoutSeconds)
		SLATE_EVENT(FOnConnected, OnConnected)
		SLATE_EVENT(FOnDisconnected, OnDisconnected)
		SLATE_EVENT(FOnReconnecting, OnReconnecting)
	SLATE_END_ARGS()


	void Construct(const FArguments& InArgs);


	/**
	 * @return Whether we have a connected state to the connection test URL.
	 */
	bool IsConnected() const;

	/**
	 * Force disconnection state.
	 */
	void ForceDisconnection();

	/**
	 * Attempt to acquire connected state, by attempting connection to the connection test URL.
	 * Used internally, but can be called externally if necessary.
	 */
	void AttemptConnection();
	
	
private:

	
	enum class EConnectionState : uint8
	{
		Connected,
		Disconnected,
		Reconnecting
	};


	void ReceiveConnectionComplete(FHttpRequestPtr, FHttpResponsePtr HttpResponse, bool bSucceeded);
	bool ReceiveConnectionTimeout(float DeltaTime);
	

	EConnectionState ConnectionState = EConnectionState::Connected;
	FString ConnectionTestURL;
	FOnConnected OnConnectedDelegate;
	FOnDisconnected OnDisconnectedDelegate;
	FOnReconnecting OnReconnectingDelegate;
	TSharedPtr<IHttpRequest> ConnectionHttpRequest;
	FTSTicker::FDelegateHandle ConnectionTimeoutTicker;
	FCriticalSection ConnectionCompleteMutex;
	float ConnectionTimeoutSeconds = 10.0f;
};