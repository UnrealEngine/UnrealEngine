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
	void AddFromString(FAnsiStringView HostList);
	void AddFromString(FStringView HostList);

	// a url that is expected to host a /status/peers endpoint with endpoints we should attempt to use
	void AddFromEndpoint(FAnsiStringView HostUrl, FAnsiStringView AccessToken);

	// produces a string of all the host candidates used for display purposes
	FString GetHostCandidatesString() const;

	bool ResolveHost(double WarningTimeoutSeconds, double TimeoutSeconds, FAnsiStringBuilderBase& OutHost, double& OutLatency);
private:
	static bool BenchmarkHostList(TConstArrayView<FString> HostCandidates, double WarningTimeoutSeconds, double TimeoutSeconds, FAnsiStringBuilderBase& OutHost, double& OutLatency);

	TArray<FString> HostCandidates;
};

} // UE
