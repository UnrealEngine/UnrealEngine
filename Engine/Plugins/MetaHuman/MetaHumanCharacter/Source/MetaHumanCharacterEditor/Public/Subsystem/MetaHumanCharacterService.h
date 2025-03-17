// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Notifications/NotificationManager.h"
#include "Templates/SharedPointer.h"
#include "MetaHumanCharacterIdentity.h"


namespace UE::MetaHuman
{
	class FTextureSynthesisServiceRequest;
	class FAutoRigServiceRequest;
	class FTextureSynthesisResponse;
	class FAutorigResponse;
	struct FTextureSynthesisRequestParams;
	struct FTargetSolveParameters;
}

/**
 * Struct holding requests to the MetaHuman Cloud Services
 */
struct FMetaHumanCharacterEditorCloudRequests
{
	// A request to obtain high resolution textures
	TSharedPtr<UE::MetaHuman::FTextureSynthesisServiceRequest> TextureSynthesis;

	// A request to auto rig a character
	TSharedPtr<UE::MetaHuman::FAutoRigServiceRequest> AutoRig;

	// The start time of the texture synthesis request
	double TextureSynthesisStartTime = 0.0f;

	// The start time of the auto rig request
	double AutoRiggingStartTime = 0.0f;

	// Handle used to update the progress on the texture download
	FProgressNotificationHandle TextureSynthesisProgressHandle;

	// Handle used to update the progress of an auto rigging request
	FProgressNotificationHandle AutoRiggingProgressHandle;

	// Permanent notification item displayed while the auto rigging request is live
	TWeakPtr<SNotificationItem> AutoRiggingNotificationItem;

	// Permanent notification item displayed while downloading high resolution textures
	TWeakPtr<SNotificationItem> TextureSynthesisNoficationItem;

	/**
	* Marks the texture synthesis request as finished and reset all of the state associated with it
	*/
	void TextureSynthesisRequestFinished();

	/**
	* Marks the auto rigging request as finished and reset all of the state associated with it
	*/
	void AutoRiggingRequestFinished();

	/**
	* Returns true if there is an active texture synthesis or auto-rigging request
	*/
	bool HasActiveRequest() const;

	/**
	* Initializes the passed FTargetSolveParameters from the input face data
	*/
	static void InitFaceAutoRigParams(
		const FMetaHumanCharacterIdentity::FState& InFaceState,
		TSharedRef<const IDNAReader> InFaceDNAReader,
		UE::MetaHuman::FTargetSolveParameters& OutAutoRigParameters);

	/**
	* Generates the face textures from the data in the service respond. 
	* Normals and cavity are assigned directly, while albedos are synthesized using InFaceTextureSynthesizer. 
	* 
	* Returns true if the Character texture objects were updated
	*/
	static bool GenerateTexturesFromResponse(
		const UE::MetaHuman::FTextureSynthesisResponse& InResponse,
		const class FMetaHumanFaceTextureSynthesizer& InFaceTextureSynthesizer,
		TSharedRef<struct FMetaHumanCharacterEditorData> InCharacterData,
		TNotNull<class UMetaHumanCharacter*> InMetaHumanCharacter);
};
