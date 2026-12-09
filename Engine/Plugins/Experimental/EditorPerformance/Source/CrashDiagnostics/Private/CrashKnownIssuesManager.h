// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class IModularFeature;
struct FEditorCrashKnownIssue;
namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::CrashDiagnostics
{

class FPublicIssueGatewayProvider;

/** What started a known issues query, to choose the notifications */
enum class ECrashKnownIssuesQueryTrigger : uint8
{
	/** The editor, on the first launch after the crash. Only a found issue shows a notification */
	Startup,
	/** The user, with the crash row context menu. Each result shows a notification */
	UserRequest,
};

/** Queries the known issues of a crash and stores them in the FEditorCrashKnownIssuesColumn of the crash row */
class FCrashKnownIssuesManager
{
public:
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnKnownIssuesChanged, UE::Editor::DataStorage::RowHandle /*Row*/);
	DECLARE_MULTICAST_DELEGATE(FOnKnownIssuesProvidersChanged);

	FCrashKnownIssuesManager();
	~FCrashKnownIssuesManager();

	/** Return true if the given file holds the saved known issues of a crash */
	static bool IsKnownIssuesFile(const FString& FilePath);

	/** Open the URL of the given issue if a registered provider found the issue and trusts its URL */
	static void LaunchTrustedIssueURL(const FEditorCrashKnownIssue& Issue);

	/** Load the known issues saved in the crash folder of the given row, if a query saved them */
	void LoadSavedKnownIssues(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow);

	/** Return true if at least one provider is registered, no known issues query is in progress for the given crash, and the crash is not an ensure or a stall */
	bool CanQueryKnownIssues(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow) const;

	/**
	 * Query the known issues of the given crash with every registered provider, if CanQueryKnownIssues returns true.
	 * The result of each provider replaces the issues of that provider in the FEditorCrashKnownIssuesColumn of the row and in the crash folder.
	 */
	void QueryKnownIssues(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow, ECrashKnownIssuesQueryTrigger QueryTrigger);

	/** Broadcast when the known issues of a crash change, and when a query for them starts or ends */
	FOnKnownIssuesChanged& OnKnownIssuesChanged()
	{
		return KnownIssuesChanged;
	}

	/** Broadcast after a provider is registered or unregistered */
	FOnKnownIssuesProvidersChanged& OnKnownIssuesProvidersChanged()
	{
		return KnownIssuesProvidersChanged;
	}

private:
	struct FKnownIssuesQuery;

	void OnModularFeatureChanged(const FName& Type, IModularFeature* ModularFeature);
	void OnQueryComplete(const FKnownIssuesQuery& Query);

private:
	TUniquePtr<FPublicIssueGatewayProvider> PublicIssueGatewayProvider;
	FOnKnownIssuesChanged KnownIssuesChanged;
	FOnKnownIssuesProvidersChanged KnownIssuesProvidersChanged;
};

}
