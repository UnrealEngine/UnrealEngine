// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Templates/PimplPtr.h"

namespace UE::MetaHuman::Authentication
{
	enum class EEosEnvironmentType
	{
		Prod,
		GameDev
	};

	struct FClientState;

	DECLARE_DELEGATE_OneParam(FOnLoginCompleteDelegate, TSharedRef<class FClient>);
	DECLARE_DELEGATE_OneParam(FOnLogoutCompleteDelegate, TSharedRef<class FClient>);

	class METAHUMANSDKEDITOR_API FClient final 
		: public TSharedFromThis<FClient>
	{
		struct FPrivateToken
		{ 
			explicit FPrivateToken() = default; 
		};
	public:
		explicit FClient(FPrivateToken PrivateToken);
		// create an instance of a MetaHuman cloud client for the given environment
		// NOTE: if GameDev the correct reserved data needs to be passed in
		static TSharedRef<FClient> CreateClient(EEosEnvironmentType EnvironmentType, void* InReserved=nullptr);
		// Log in asynchronously and invoke delegate when done
		void LoginAsync(FOnLoginCompleteDelegate&& OnLoginCompleteDelegate);
		// Log out asynchronously and invoke delegate when done
		void LogoutAsync(FOnLogoutCompleteDelegate && OnLogoutCompleteDelegate);
		// Get an auth token string for the currently logged in user
		bool GetAuthTokenForLoggedInUser(FString& OutAuthToken);
	private:		
		TPimplPtr<FClientState> ClientState;
	};
}