// Copyright Epic Games, Inc. All Rights Reserved.

#include "Experimental/BuildListRetriever.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Serialization/CompactBinaryWriter.h"

namespace UE::Zen::Build
{

FBuildListRetriever::FBuildListRetriever()
{
	ServiceInstance = MakeShared<FBuildServiceInstance>();
}

void FBuildListRetriever::ConnectToBuildService()
{
	if (bConnected)
		return;

	bConnected = true;
	ServiceInstance->OnRefreshNamespacesAndBucketsComplete().AddSP(this, &FBuildListRetriever::OnNamespacesAndBucketsRefreshed);
	ServiceInstance->Connect(!FApp::IsUnattended(), [this]
		(UE::Zen::Build::FBuildServiceInstance::EConnectionState ConnectionState,
			UE::Zen::Build::FBuildServiceInstance::EConnectionFailureReason FailureReason)
		{
			if (ConnectionState == UE::Zen::Build::FBuildServiceInstance::EConnectionState::ConnectionSucceeded)
			{
				ServiceInstance->RefreshNamespacesAndBuckets();
			}
		});
}

void FBuildListRetriever::OnNamespacesAndBucketsRefreshed()
{
	ExecuteOnGameThread(UE_SOURCE_LOCATION,
		[this]
		{
			ReadyToIssueBuildQuery = true;
		});
}

bool FBuildListRetriever::QueryBuilds(const FString& InProjectName, const FString& InBuildType, const FString& InStream, FOnQueriesComplete&& InOnQueriesCompleteCallback)
{
	check(IsInGameThread());
	if (ReadyToIssueBuildQuery)
	{
		ProjectName = InProjectName;
		BuildType = InBuildType;
		Stream = InStream;
		OnQueriesCompleteCallback = MoveTemp(InOnQueriesCompleteCallback);

		IssueBuildQueries();
		return true;
	}
	else
	{
		// Don't do anything if an existing query is in flight
		return false;
	}
}

void FBuildListRetriever::IssueBuildQueries()
{
	check(IsInGameThread());

	TMultiMap<FString, FString> NamespacesAndBuckets = ServiceInstance->GetNamespacesAndBuckets();
	
	auto StringToSegmentViews = [](const FString& Str, TArray<FStringView>& OutViews)
		{
			FStringView WorkingStringView(Str);
			int32 CurrentIndex = 0;
			while (WorkingStringView.FindChar(TCHAR('.'), CurrentIndex))
			{
				if (CurrentIndex != 0)
				{
					OutViews.Add(WorkingStringView.Left(CurrentIndex));
				}
				WorkingStringView.RightChopInline(CurrentIndex + 1);
			}
			if (!WorkingStringView.IsEmpty())
			{
				OutViews.Add(WorkingStringView);
			}
		};

	FString BucketRegex = FString::Printf(TEXT("%s\\.%s\\.%s\\..*"), *ProjectName, *BuildType, *Stream);
	FString BucketPrefix = FString::Printf(TEXT("%s.%s.%s."), *ProjectName, *BuildType, *Stream);
	TArray<FString> Namespaces;
	TArray<FString> NamespacesToQuery;
	NamespacesAndBuckets.GetKeys(Namespaces);

	for (const FString& Namespace : Namespaces)
	{
		TArray<FString> BucketsInNamespace;
		NamespacesAndBuckets.MultiFind(Namespace, BucketsInNamespace);
		for (const FString& Bucket : BucketsInNamespace)
		{
			if (Bucket.StartsWith(BucketPrefix))
			{
				NamespacesToQuery.Add(Namespace);
				break;
			}
		}
	}

	if (NamespacesToQuery.Num() > 0)
	{
		ReadyToIssueBuildQuery = false;
		
		TSharedPtr<FListBuildsState> PendingQueryState = MakeShared<FListBuildsState>();
		PendingQueryState->PendingQueries = NamespacesToQuery.Num();
		PendingQueryState->QueryState.SetNum(NamespacesToQuery.Num());
		uint32 QueryIndex = 0;

		for (const FString& Namespace : NamespacesToQuery)
		{
			FCbWriter QueryWriter;
			QueryWriter.BeginObject();
			QueryWriter.BeginObject("isPreflight");
			QueryWriter.AddString("$eq", "false");
			QueryWriter.EndObject();// isPreflight
			QueryWriter.EndObject();// query

			ServiceInstance->ListBuildsAcrossBuckets(Namespace, BucketRegex, QueryWriter.Save().AsObject(),
				[this, QueryIndex, Namespace = FString(Namespace),
				PendingQueryState]
				(TArray<FBuildServiceInstance::FBuildRecord>&& Results) mutable
				{
					FBuildState& NewBuildState = PendingQueryState->QueryState[QueryIndex];
					NewBuildState.Namespace = MoveTemp(Namespace);
					NewBuildState.Results = MoveTemp(Results);

					if (--PendingQueryState->PendingQueries == 0)
					{
						// All queries complete
						ExtractBuildsFromQueryResult(*PendingQueryState);

						ExecuteOnGameThread(UE_SOURCE_LOCATION,
							[this]
							{
								if (OnQueriesCompleteCallback)
								{
									OnQueriesCompleteCallback(PerPlatformBuilds);
								}
								ReadyToIssueBuildQuery = true;
							});
					}
				});

			++QueryIndex;
		}
	}
}

void FBuildListRetriever::ExtractBuildsFromQueryResult(FListBuildsState& ListBuildsState)
{
	PerPlatformBuilds.Reset();
	for (FBuildState& BuildState : ListBuildsState.QueryState)
	{
		for (FBuildServiceInstance::FBuildRecord& BuildRecord : BuildState.Results)
		{
			TArray<int32>& Builds = PerPlatformBuilds.FindOrAdd(BuildRecord.GetCookPlatform());
			FString CommitIdentifier = BuildRecord.GetCommitIdentifier();
			Builds.Add(FCString::Atoi(*CommitIdentifier));
		}
	}

	// Sort builds in ascending order for each platform
	for (auto& Pair : PerPlatformBuilds)
	{
		Pair.Value.Sort(TLess<int32>());
	}
}

} // namespace UE::Zen::Build
