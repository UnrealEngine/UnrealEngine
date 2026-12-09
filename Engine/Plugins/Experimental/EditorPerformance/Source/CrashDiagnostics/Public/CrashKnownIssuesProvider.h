// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/TedsCrashColumns.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#define UE_API CRASHDIAGNOSTICS_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::CrashDiagnostics
{

/**
 * Finds the issues linked to a crash.
 * Register a provider with IModularFeatures under GetModularFeatureName(). Each query asks every registered provider.
 * CrashDiagnostics registers a provider which asks the crash reporter public issue service.
 * A provider can read any column of the crash row and return any type of link.
 */
class ICrashKnownIssuesProvider : public IModularFeature
{
public:
	/**
	 * Receives the issues found, or no value if the query failed.
	 * The issues saved by an earlier query of this provider stay after a failed query, and an empty array removes them
	 */
	using FOnQueryComplete = TFunction<void(TOptional<TArray<FEditorCrashKnownIssue>>&& Issues)>;

	static FName GetModularFeatureName()
	{
		static const FName FeatureName("CrashKnownIssuesProvider");
		return FeatureName;
	}

	/** Return the registered provider with the given name, or null if none is registered */
	static UE_API ICrashKnownIssuesProvider* FindProvider(FName ProviderName);

	/** Return true if a registered provider found the given issue and trusts its URL */
	static UE_API bool IsTrustedIssue(const FEditorCrashKnownIssue& Issue);

	/**
	 * Query the issues of the crash in the given row, and call OnComplete exactly once, on the game thread, with the result.
	 * Set the ProviderName of each issue to GetProviderName(), because CrashDiagnostics drops the issues with another name.
	 */
	virtual void QueryKnownIssues(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow, FOnQueryComplete OnComplete) = 0;

	/** Return the name saved with each issue found by this provider */
	virtual FName GetProviderName() const = 0;

	/** Return the priority of the issues found by this provider. CrashDiagnostics shows the issues of a higher priority first */
	virtual int32 GetPriority() const
	{
		return 0;
	}

	/** Return true if the given issue URL is safe to open with LaunchURL, which opens any protocol */
	virtual bool IsTrustedURL(const FString& URL) const = 0;

protected:
	~ICrashKnownIssuesProvider() = default;
};

}

#undef UE_API
