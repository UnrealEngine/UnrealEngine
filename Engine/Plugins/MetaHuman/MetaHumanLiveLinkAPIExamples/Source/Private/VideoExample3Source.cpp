// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample3Source.h"
#include "VideoExample3Subject.h"

#include "UObject/Package.h"
#include "Async/TaskGraphInterfaces.h"
#include "Async/Async.h"

#define LOCTEXT_NAMESPACE "VideoExample3"



FVideoExample3Source::FVideoExample3Source()
{
	FIPv4Address Localhost;
	FIPv4Address::Parse("127.0.0.1", Localhost);

	Listener = MakeUnique<FTcpListener>(FIPv4Endpoint(Localhost, 5353));

	Listener->OnConnectionAccepted().BindRaw(this, &FVideoExample3Source::OnNewConnection);
}

FText FVideoExample3Source::GetSourceType() const
{
	return LOCTEXT("SourceType", "Video Example 3");
}

TSharedPtr<FMetaHumanLocalLiveLinkSubject> FVideoExample3Source::CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	return MakeShared<FVideoExample3Subject>(LiveLinkClient, SourceGuid, InSubjectName, Cast<UMetaHumanVideoBaseLiveLinkSubjectSettings>(InSettings), ClientSocket);
}

bool FVideoExample3Source::OnNewConnection(FSocket* InSocket, const FIPv4Endpoint& InEndpoint)
{
	ClientSocket = InSocket;

	AsyncTask(ENamedThreads::GameThread, [this]() // OnNewConnection is called in a non-game thread. UObject creation needs to be done in game thread
	{	
		UMetaHumanVideoBaseLiveLinkSubjectSettings* SubjectSettings = CreateSubjectSettings<UMetaHumanVideoBaseLiveLinkSubjectSettings>();

		RequestSubjectCreation(FString::Printf(TEXT("Video Example 3 - %c"), SubjectCount + 65), SubjectSettings);
		SubjectCount++;
	});

	return true;
}

#undef LOCTEXT_NAMESPACE
