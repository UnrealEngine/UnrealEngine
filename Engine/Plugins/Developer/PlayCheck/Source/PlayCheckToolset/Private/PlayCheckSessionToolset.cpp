// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSessionToolset.h"
#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "PlayCheckToolsetErrors.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSessionToolset)

FPlayCheckPlayerList UPlayCheckSessionToolset::ListPlayers()
{
	// Through the resolver, so the numbers and the default player are exactly the ones every selector takes.
	FPlayCheckPlayerList PlayerList;
	for (const FPlayCheckPlayer& LivePlayer : UE::PlayCheck::ListLivePlayers())
	{
		const FPlayCheckPlayerInfo& Info = PlayerList.Players.Add_GetRef(UE::PlayCheck::DescribePlayerInfo(LivePlayer));
		if (Info.bIsDefault)
		{
			PlayerList.DefaultPlayer = Info.Number;
		}
	}
	PlayerList.bHasPlayWorld = !PlayerList.Players.IsEmpty();
	UE_LOGF(LogPlayCheckToolset, Log, "ListPlayers: %d live player(s), default player %d", PlayerList.Players.Num(), PlayerList.DefaultPlayer);
	return PlayerList;
}

UPlayCheckSessionAsyncResult* UPlayCheckSessionToolset::StartSession(const FPlayCheckSessionOptions& Options)
{
	UPlayCheckSessionAsyncResult* const Result = NewObject<UPlayCheckSessionAsyncResult>();
	UE::PlayCheck::StartSession(Options,
		[StrongResult = TStrongObjectPtr<UPlayCheckSessionAsyncResult>(Result)](const FPlayCheckSessionResult& SessionResult, const FString& Error)
		{
			if (Error.IsEmpty())
			{
				UE_LOGF(LogPlayCheckToolset, Log, "StartSession: started with %d player(s)", SessionResult.Players.Num());
				StrongResult->SetValue(SessionResult);
			}
			else
			{
				StrongResult->SetError(Error);
			}
		});
	return Result;
}

UPlayCheckSessionAsyncResult* UPlayCheckSessionToolset::AddClient(const FPlayCheckAddClientOptions& Options)
{
	UPlayCheckSessionAsyncResult* const Result = NewObject<UPlayCheckSessionAsyncResult>();
	UE::PlayCheck::AddClient(Options,
		[StrongResult = TStrongObjectPtr<UPlayCheckSessionAsyncResult>(Result)](const FPlayCheckSessionResult& SessionResult, const FString& Error)
		{
			if (Error.IsEmpty())
			{
				UE_LOGF(LogPlayCheckToolset, Log, "AddClient: player %d joined; %d player(s) in the session", SessionResult.AddedPlayer, SessionResult.Players.Num());
				StrongResult->SetValue(SessionResult);
			}
			else
			{
				StrongResult->SetError(Error);
			}
		});
	return Result;
}

UPlayCheckSessionAsyncResult* UPlayCheckSessionToolset::RemoveClient(const FPlayCheckRemoveClientOptions& Options)
{
	UPlayCheckSessionAsyncResult* const Result = NewObject<UPlayCheckSessionAsyncResult>();
	UE::PlayCheck::RemoveClient(Options,
		[StrongResult = TStrongObjectPtr<UPlayCheckSessionAsyncResult>(Result)](const FPlayCheckSessionResult& SessionResult, const FString& Error)
		{
			if (Error.IsEmpty())
			{
				UE_LOGF(LogPlayCheckToolset, Log, "RemoveClient: player %d left; %d player(s) live", SessionResult.RemovedPlayer, SessionResult.Players.Num());
				StrongResult->SetValue(SessionResult);
			}
			else
			{
				StrongResult->SetError(Error);
			}
		});
	return Result;
}

UAsyncFunctionResultVoid* UPlayCheckSessionToolset::StopSession(const FString& Owner, const bool bForce)
{
	UAsyncFunctionResultVoid* const Result = NewObject<UAsyncFunctionResultVoid>();
	UE::PlayCheck::StopSession(Owner, bForce, [StrongResult = TStrongObjectPtr<UAsyncFunctionResultVoid>(Result)](const FString& Error)
	{
		if (Error.IsEmpty())
		{
			StrongResult->SetCompleted();
		}
		else
		{
			StrongResult->SetError(Error);
		}
	});
	return Result;
}

FPlayCheckSessionStatus UPlayCheckSessionToolset::GetSessionStatus()
{
	return UE::PlayCheck::GetSessionStatus();
}

FPlayCheckDesktop UPlayCheckSessionToolset::DescribeDesktop()
{
	FPlayCheckDesktop Desktop;
	FString Error;
	if (!UE::PlayCheck::DescribeDesktop(Desktop, Error))
	{
		UE::PlayCheckToolset::RaiseToolError(Error);
	}
	return Desktop;
}

FPlayCheckPlayerList UPlayCheckSessionToolset::ArrangeWindows(const TArray<FPlayCheckWindowPlacement>& Windows)
{
	FString Error;
	if (!UE::PlayCheck::ArrangeWindows(Windows, Error))
	{
		UE::PlayCheckToolset::RaiseToolError(Error);
		return FPlayCheckPlayerList();
	}
	return ListPlayers();
}

bool UPlayCheckSessionToolset::SetRenderMode(const EPlayCheckRenderMode Mode, const TOptional<TArray<int32>>& Players)
{
	const TConstArrayView<int32> Selector = Players.IsSet() ? TConstArrayView<int32>(Players.GetValue()) : TConstArrayView<int32>();
	TArray<FPlayCheckPlayer> Switched;
	FString Error;
	if (!UE::PlayCheck::SetRenderMode(Selector, Mode, Switched, Error))
	{
		UE::PlayCheckToolset::RaiseToolError(Error);
		return false;
	}
	UE_LOGF(LogPlayCheckToolset, Log, "SetRenderMode: players %ls are %ls",
		*FString::JoinBy(Switched, TEXT(", "), [](const FPlayCheckPlayer& Player) { return FString::FromInt(Player.Number); }),
		UE::PlayCheck::GetRenderModeName(Mode));
	return true;
}
