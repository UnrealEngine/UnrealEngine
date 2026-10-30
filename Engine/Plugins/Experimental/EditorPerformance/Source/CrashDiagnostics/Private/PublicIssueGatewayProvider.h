// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CrashKnownIssuesProvider.h"
#include "HttpFwd.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

namespace FHttpRetrySystem
{
	class FManager;
}

namespace UE::Editor::CrashDiagnostics
{

/** Asks the crash reporter public issue service for the public issues of a crash */
class FPublicIssueGatewayProvider final : public ICrashKnownIssuesProvider
{
public:
	/** Cancel the pending requests as failed queries, so that the editor does not wait for them at exit */
	~FPublicIssueGatewayProvider();

	// ICrashKnownIssuesProvider
	virtual void QueryKnownIssues(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow, FOnQueryComplete OnComplete) override;
	virtual FName GetProviderName() const override;
	virtual bool IsTrustedURL(const FString& URL) const override;
	// ~ICrashKnownIssuesProvider

private:
	TSharedPtr<FHttpRetrySystem::FManager> RetryManager;
	TArray<FHttpRequestRef> PendingRequests;
};

}
