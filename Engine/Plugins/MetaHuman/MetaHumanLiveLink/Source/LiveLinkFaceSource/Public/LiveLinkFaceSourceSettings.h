// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LiveLinkSourceSettings.h"
#include "Misc/Optional.h"

#include "LiveLinkFaceSourceSettings.generated.h"

class FLiveLinkFaceSource;
class FRegexPattern;
struct FIPv4Address;

UCLASS()
class LIVELINKFACESOURCE_API ULiveLinkFaceSourceSettings : public ULiveLinkSourceSettings
{
public:

	GENERATED_BODY()

	/** Initialize the source settings with the owning source and a connection string in the format 'ADDRESS:PORT' **/
	void Init(FLiveLinkFaceSource* InSource, const FString& InConnectionString);

	/** Update the stored address value **/
	void SetAddress(const FString& InAddress);

	/** Store the local IPv4 selection exactly; unset means Automatic, while set-empty is invalid. **/
	void SetLocalAddress(TOptional<FString> InLocalAddress);

	/** Update the stored port value **/
	void SetPort(const uint16 InPort);

	/** Update the stored subject name value **/
	void SetSubjectName(const FString& InSubjectName);

	/** Request the owning Live Link source to connect to the server **/
	bool RequestConnect();

	/** Check whether the stored address is valid **/
	bool IsAddressValid() const;

	/** Get the stored address value **/
	const FString& GetAddress() const;

	/** Get the stored local IPv4 selection; unset means Automatic. **/
	const TOptional<FString>& GetLocalAddress() const;

	/** Get the stored port value **/
	const uint16 GetPort() const;

	/** Get the store subject name value **/
	const FString& GetSubjectName() const;

	// Static address helpers

	/** Parse the supplied local selection without querying adapters. Returns false and a reason for invalid values. **/
	static bool ParseLocalAddress(const TOptional<FString>& InLocalAddress, TOptional<FIPv4Address>& OutLocalAddress, FText& OutError);

	/** Parse the supplied selection and check current local adapter availability. Only use OutLocalAddress on success. **/
	static bool ValidateLocalAddress(const TOptional<FString>& InLocalAddress, TOptional<FIPv4Address>& OutLocalAddress, FText& OutError);

private:

	static const FString IPAddressRegex;

	FLiveLinkFaceSource* Source = nullptr;
	FString Address;

	/** Local TCP source address. Unset selects Automatic; a set value must be a valid local IPv4 address. **/
	UPROPERTY()
	TOptional<FString> LocalAddress;

	uint16 Port = 14785; // If you change this be sure to update the default port number in LiveLinkFaceSourceBlueprint.h
	FString SubjectName;

	void UpdateConnectionString();
	
};
