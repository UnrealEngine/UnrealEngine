// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Cooker/CookArtifact.h"
#include "Cooker/MPCollector.h"
#include "CoreTypes.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class ITargetPlatform;
class ITargetPlatformManagerModule;
namespace UE::Cook { class ICookHost; }
namespace UE::Cook { struct FTickStackData; }
namespace UE::Cook { struct FZenShaderCookState; }


extern bool bDisableShaderCompilationDuringCookOnTheFly;
extern bool bAllowIncompleteShaderMapsDuringCookOnTheFly;

namespace UE::Cook
{

inline constexpr FUtf8StringView ShaderLibraryDescriptionAttachmentKey = UTF8TEXTVIEW("meta.shaderlibrary.description");

void TickShaderCompilingManager(ICookHost& Host, FTickStackData& StackData);

/** CookMultiprocess collector for ShaderLibrary data. */
class FShaderLibraryCollector : public IMPCollector
{
public:
	explicit FShaderLibraryCollector(UCookOnTheFlyServer& InCOTFS) : COTFS(InCOTFS) {}
	virtual FGuid GetMessageType() const override;
	virtual const TCHAR* GetDebugName() const override;

	virtual void ClientTick(FMPCollectorClientTickContext& Context) override;
	virtual void ClientTickPackage(FMPCollectorClientTickPackageContext& Context) override;
	virtual void ServerReceiveMessage(FMPCollectorServerMessageContext& Context, FCbObjectView Message) override;

private:
	UCookOnTheFlyServer& COTFS;
public:
	static FGuid MessageType;
	static constexpr ANSICHAR RootObjectID[2]{ "S" };
};

/** CookArtifact to manage the shaderlibraries in the cook's OutputFolder. */
class FShaderLibraryCookArtifact : public ICookArtifact
{
public:
	FShaderLibraryCookArtifact(UCookOnTheFlyServer& InCOTFS);
	virtual ~FShaderLibraryCookArtifact() override;
	virtual FString GetArtifactName() const override;
	/** CookWorkers record the shader descriptions of the packages they save in the Zen shader state. */
	virtual bool RegisterOnCookWorker() const override { return true; }
	virtual FConfigFile CalculateCurrentSettings(ICookInfo& CookInfo, const ITargetPlatform* TargetPlatform) override;
	virtual void CompareSettings(UE::Cook::Artifact::FCompareSettingsContext& Context) override;
	virtual void OnInvalidate(const ITargetPlatform* TargetPlatform) override;
	virtual void OnFullRecook(const ITargetPlatform* TargetPlatform) override;
	virtual void UpdateOplogPackages(UE::Cook::Artifact::FUpdateOplogPackagesContext& Context) override;

	void CleanIntermediateFiles(const ITargetPlatform* TargetPlatform);

	/** The cooker's per-session Zen shader state. Null unless the current cook session selected Zen shader output. */
	static FZenShaderCookState* GetZenShaderCookState(const UCookOnTheFlyServer& COTFS);
	/**
	 * The artifact persists across in-process cook sessions but this state does not. Discards the previous
	 * session's state, and creates empty state if the new session uses Zen shader output.
	 */
	void ResetZenShaderCookState(bool bZenShaderOutput);

private:
	UCookOnTheFlyServer& COTFS;
	TUniquePtr<FZenShaderCookState> ZenShaderCookState;
};

} // namespace UE::Cook

namespace UE::Cook::CVarControl
{

void UpdateShaderCookingCVars(ITargetPlatformManagerModule* TPM, int32 CookTimeCVarControl,
	const ITargetPlatform* Platform, FName PlatformName);

} // namespace UE::Cook::CVarControl


///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////

namespace UE::Cook
{

inline FGuid FShaderLibraryCollector::GetMessageType() const
{
	return MessageType;
}

inline const TCHAR* FShaderLibraryCollector::GetDebugName() const
{
	return TEXT("FShaderLibraryCollector");
}

} // namespace UE::Cook