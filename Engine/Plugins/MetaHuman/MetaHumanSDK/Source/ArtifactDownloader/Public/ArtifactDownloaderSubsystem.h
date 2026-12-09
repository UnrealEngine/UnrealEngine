// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "ArtifactDownloaderTypes.h"

#include "ArtifactDownloaderSubsystem.generated.h"

class UArtifactDownloaderSubsystem;

namespace UE::ArtifactDownloader
{
struct FSubsystemTestHook;
}

/** Stops one Query or Get. Game thread. */
class FArtifactRequestHandle
{
public:
	/** No progress and no OnComplete after this returns. Safe to call twice, and after the end. */
	ARTIFACTDOWNLOADER_API void Cancel();

	/** True once OnComplete has fired, or after Cancel. */
	ARTIFACTDOWNLOADER_API bool IsDone() const;

	/** The id in the log. */
	ARTIFACTDOWNLOADER_API FGuid GetRequestId() const;

private:
	friend class UArtifactDownloaderSubsystem;
	FArtifactRequestHandle(UArtifactDownloaderSubsystem* InOwner, const FGuid& InRequestId);

	TWeakObjectPtr<UArtifactDownloaderSubsystem> Owner;
	FGuid RequestId;
	bool bDone = false;
};

/**
 * Gets files of the hosted content service onto disk, verified. Game thread only.
 * From GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>().
 */
UCLASS(MinimalAPI)
class UArtifactDownloaderSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	/** Cancels every request. No callback fires. */
	virtual void Deinitialize() override;

	/** The version on disk at the path, unset when none is known. No network. False on bad input. */
	ARTIFACTDOWNLOADER_API bool GetLocalVersion(const FString& ItemId, const FString& TargetPath, FArtifactLocalResult& OutResult) const;

	/** Asks what the service offers and what is on disk. False on bad input, else OnComplete fires once. */
	ARTIFACTDOWNLOADER_API bool QueryItem(const FArtifactQueryRequest& Request, TSharedPtr<FArtifactRequestHandle>& OutHandle);

	/** Puts a verified version at the path, Gets in order. False on bad input, else OnComplete fires once. */
	ARTIFACTDOWNLOADER_API bool GetItem(const FArtifactGetRequest& Request, TSharedPtr<FArtifactRequestHandle>& OutHandle);

private:
	friend class FArtifactRequestHandle;
	friend struct UE::ArtifactDownloader::FSubsystemTestHook;

	void CancelRequest(const FGuid& RequestId);

	/** Queue, Queries, service and account watch. Made in Initialize, dropped in Deinitialize. */
	struct FImpl;
	TSharedPtr<FImpl> Impl;
};

#if WITH_DEV_AUTOMATION_TESTS

class IEditorAccount;

namespace UE::ArtifactDownloader
{
struct FSubsystemTestHook
{
	/** A test's own subsystem with the test's host, service URL and token. Call Deinitialize() when done. */
	static UArtifactDownloaderSubsystem* Make(
	    TFunction<IEditorAccount*()> AccountFinder, TFunction<bool(FString& OutUrl)> UrlSource, TFunction<FString()> TokenGetter
	);

	/** Tells the subsystem that the host account unregistered, as the editor does. */
	static void UnregisterHost(UArtifactDownloaderSubsystem& Subsystem, IEditorAccount& Account);
};
} // namespace UE::ArtifactDownloader

#endif // WITH_DEV_AUTOMATION_TESTS
