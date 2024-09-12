// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"

namespace UE
{

class FHttpHostBuilder
{
public:
    // accept a semicolon seperated list of hosts to pick from
	void AddFromString(const FAnsiStringView HostList);
	void AddFromString(FString HostList);

	// a url that is expected to host a /status/peers endpoint with endpoints we should attempt to use
	void AddFromEndpoint(const FAnsiStringView HostUrl, const FAnsiStringView AccessToken);

	FString GetHostCandidatesString();

	bool ResolveHost(double WarningTimeoutSeconds, double TimeoutSeconds, FAnsiStringBuilderBase& OutHost, double& OutLatency);
private:
	bool BenchmarkHostList(const TArray<FString> HostCandidates, double WarningTimeoutSeconds, double TimeoutSeconds, FAnsiStringBuilderBase& OutHost, double& OutLatency);

	TArray<FString> HostCandidates;
};

} // UE
