// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "PlayCheckCameraToolset.h"
#include "PlayCheckCaptureToolset.h"
#include "PlayCheckDriveToolset.h"
#include "PlayCheckSessionToolset.h"
#include "PlayCheckToolsetErrors.h"

class FPlayCheckToolsetModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		UToolsetRegistry::RegisterToolsetClass(UPlayCheckCaptureToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UPlayCheckCameraToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UPlayCheckDriveToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UPlayCheckSessionToolset::StaticClass());
		UToolsetRegistry::EnableCookedRuntimeSupport(TEXT("PlayCheck"));

		// One always-on line in every connected agent's instructions, so an agent knows PlayCheck is here before it ever
		// searches the toolsets. The registry is absent only where its module is not loaded, and then no agent is connected.
		if (UE::ToolsetRegistry::FToolsetRegistry* const Registry = UE::ToolsetRegistry::FToolsetRegistry::Get())
		{
			GatherInstructionsHandle = Registry->OnGatherInstructions().AddStatic(&FPlayCheckToolsetModule::GatherInstructions);
			UE_LOGF(LogPlayCheckToolset, Verbose, "PlayCheckToolset: added its line to the agent instructions");
		}
	}

	virtual void ShutdownModule() override
	{
		if (UE::ToolsetRegistry::FToolsetRegistry* const Registry = UE::ToolsetRegistry::FToolsetRegistry::Get())
		{
			Registry->OnGatherInstructions().Remove(GatherInstructionsHandle);
		}
		GatherInstructionsHandle.Reset();
		UToolsetRegistry::UnregisterToolsetClass(UPlayCheckSessionToolset::StaticClass());
		UE::PlayCheckToolset::RestoreScreenMessages();
		UToolsetRegistry::UnregisterToolsetClass(UPlayCheckDriveToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UPlayCheckCameraToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UPlayCheckCaptureToolset::StaticClass());
	}

	static void GatherInstructions(TArray<FString>& OutInstructions)
	{
		// Skills are listed by a toolset only the editor registers, so -game and cooked processes get the line without them.
		const FString SkillClause = GIsEditor
			? FString(TEXT(" Load the PlayCheck skill first (AgentSkillToolset GetSkills /Script/PlayCheckToolset.PlayCheckSkill)."))
			: FString();
		OutInstructions.Add(FString(TEXT(
			"PlayCheck is available: after changing gameplay, animation, cameras, VFX or multiplayer, drive and film the running "
			"game yourself with the PlayCheck toolsets and read the frames before calling the change done.")) + SkillClause);
	}

	FDelegateHandle GatherInstructionsHandle;
};

IMPLEMENT_MODULE(FPlayCheckToolsetModule, PlayCheckToolset)
