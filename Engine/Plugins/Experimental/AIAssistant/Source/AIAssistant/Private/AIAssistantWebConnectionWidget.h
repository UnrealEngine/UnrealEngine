// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#pragma once


#include "Widgets/SCompoundWidget.h"
#include "Containers/Ticker.h"


class SAIAssistantWebConnectionWidget :
	public SCompoundWidget
{
public:


	DECLARE_DELEGATE(FOnConnected);
	DECLARE_DELEGATE(FOnDisconnected);
	DECLARE_DELEGATE(FOnReconnect);


	enum class EConnectionState : uint8
	{
		Connected,
		Disconnected,
		Reconnecting
	};


	using FOnRequestConnectionState = TFunction<EConnectionState()>;
	
	
	SLATE_BEGIN_ARGS(SAIAssistantWebConnectionWidget) :
		_bUseReconnectingTicker(true)
		{
		}
		SLATE_ARGUMENT(bool, bUseReconnectingTicker)
		SLATE_ARGUMENT(FOnRequestConnectionState, OnRequestConnectionState)
		SLATE_EVENT(FOnConnected, OnConnected)
		SLATE_EVENT(FOnDisconnected, OnDisconnected)
		SLATE_EVENT(FOnReconnect, OnReconnect)
	SLATE_END_ARGS()


	AIASSISTANT_API void Construct(const FArguments& InArgs);


	/**
	 * @return The current connection state.
	 */
	AIASSISTANT_API EConnectionState GetConnectionState() const;

	/**
	 * Force disconnected state.
	 */
	AIASSISTANT_API void Disconnect();

	/**
	 * Force connected state, for a connection that the owner regained without a reconnect.
	 */
	AIASSISTANT_API void Connect();

	/**
	 * Start attempt to acquire connected state.
	 */
	AIASSISTANT_API void StartReconnecting();
	
	/**
	 * Stop attempting to acquire connected state.
	 */
	AIASSISTANT_API void StopReconnecting();

	/**
	 * Update to check reconnection. Should probably only call this if not using the reconnecting ticker, which calls this automatically.
	 */
	AIASSISTANT_API void UpdateReconnecting();

	/**
	 * Set a line under the message that says why the connection failed. Empty hides it.
	 */
	AIASSISTANT_API void SetDetail(const FText& InDetail);
	AIASSISTANT_API const FText& GetDetail() const;


private:

	
	bool ReceiveReconnectingTickerUpdate(float DeltaTime);
	

	EConnectionState ConnectionState = EConnectionState::Connected;
	FOnConnected OnConnectedDelegate;
	FOnDisconnected OnDisconnectedDelegate;
	FOnReconnect OnReconnectDelegate;
	bool bUseReconnectingTicker = true;
	FTSTicker::FDelegateHandle ReconnectingTicker;
	FOnRequestConnectionState OnRequestConnectionStateFunction;
	double LastReconnectAttemptSeconds = 0.0;
	FText Detail;
};


