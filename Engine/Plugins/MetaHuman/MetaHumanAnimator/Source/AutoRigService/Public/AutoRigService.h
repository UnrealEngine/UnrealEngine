// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"

struct FTargetSolveParameters
{
	FString IdentityName;
	// default
	int32 Height = 0;
	// default
	int32 BodyTypeIndex = 2;
	// By default, MetaHuman will be uploaded to Quixel backend
	bool bUpload = true;
	// Placeholder for conformed face vertices
	TArray<FVector> ConformedFaceVertices;
	// Placeholder for conformed left eye vertices
	TArray<FVector> ConformedLeftEyeVertices;
	// Placeholder for conformed right eye vertices
	TArray<FVector> ConformedRightEyeVertices;
};

enum class ESolveRequestResult
{
	Ok,
	Busy,
	Unauthorized,
	EulaNotAccepted,
	InvalidArguments,
	ServerError,
	LoginFailed
};

DECLARE_DELEGATE_OneParam(FSolveRequestFinishedDelegate, const TArray<uint8>& Data);
DECLARE_DELEGATE_OneParam(FSolveFailedDelegate, ESolveRequestResult RequestResult);

/*
* This class is used to establish communication with the autorigging service in order to get the DNA data
* The public delegates should be set to the required callback functions for relevant functionality:
* Internally the AR service is invoked to log in, EULA accept dialog and get the DNA information back
* Implementing a basic, and fixed, state machine using delegates which roughly goes through the following steps
*
*    Is session still valid? (/sessionInfo) -> no -> login (/login)
*             \                                    /
*              yes           _____________________/
*               \           /
*              has user accepted EULA? -> no -> display EULA and require acceptance (/eula/accept)
*                 \                                 /
*                 yes        ______________________/
*                   \       /
*                  do service request
*                    \
*                    succeeded? -> no -> invoke user failure delegate
*                     \
*                      yes
*                       \
*                       invoke user success delegate
*
*/

class AUTORIGSERVICE_API FAutoRigService
{
public:

	FAutoRigService();
	~FAutoRigService();

	// Calling the AR service to implement the solve. Passed in solve params are moved to the Impl class
	void SolveForTarget(const FTargetSolveParameters& InSolveParams);

	void LogInToService();

	/** This function checks if there's a session stored. There is NO request sent to check if the token is actually valid */
	bool IsLoggedIn();

	FSimpleDelegate OnSolveBeginDelegate;
	FSolveFailedDelegate OnSolveFailedDelegate;
	FSolveRequestFinishedDelegate OnSolveRequestFinishedDelegate;

private:

	void SendSolveRequest();
	void OrchestrateActionFromSessionResponse(TSharedPtr<class IHttpResponse> InResponse, bool bDisplayLoginMessage);

	class FARServiceImpl;
	TPimplPtr<FARServiceImpl> Impl;
};