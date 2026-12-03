// Copyright Epic Games, Inc. All Rights Reserved.

#include "MarkdownSkillScanController.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/AgentSkill.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogAgentMarkdownSkills, Log, All);

/** Publishes the Markdown skills of mounted plugins. Enabling this plugin is the opt-in; all operations run on the game thread. */
class FAgentMarkdownSkillsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		check(IsInGameThread());
		bStopped = false;
		Controller = MakeUnique<UE::AgentMarkdownSkills::Private::FScanController>();
		MountStateHandle = IPluginManager::Get().OnPluginMountStateChanged().AddRaw(this, &FAgentMarkdownSkillsModule::OnPluginMountStateChanged);
		ExitHandle = FCoreDelegates::OnPreExit.AddRaw(this, &FAgentMarkdownSkillsModule::Stop);
		RefreshCommand = IConsoleManager::Get().RegisterConsoleCommand(TEXT("AgentMarkdownSkills.Refresh"), TEXT("Rescan enabled plugin Markdown skills."),
			FConsoleCommandDelegate::CreateRaw(this, &FAgentMarkdownSkillsModule::Refresh), ECVF_Default);
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAgentMarkdownSkillsModule::Tick));
		UE::ToolsetRegistry::SetAgentSkillSnapshotPublisher([this]() { PublishNow(); });
		Refresh();
	}

	virtual bool SupportsDynamicReloading() override { return false; }
	virtual void ShutdownModule() override { Stop(); }

private:
	void OnPluginMountStateChanged(IPlugin& Plugin)
	{
		if (!Plugin.IsMounted())
		{
			// An unmounted plugin's skills stop being readable now, not when the rescan lands.
			UE::ToolsetRegistry::RemoveAgentSkillSnapshotRecords(FString::Printf(TEXT("skill://%s/"), *Plugin.GetName()));
		}

		Refresh();
	}

	/** Coalesces a rescan of the mounted plugins. The published skills stay readable until its result replaces them. */
	void Refresh()
	{
		check(IsInGameThread());
		if (bStopped)
		{
			return;
		}

		TArray<UE::AgentCapability::FPluginSkillSource> Sources;
		for (const TSharedRef<IPlugin>& Plugin : GetSourcePlugins())
		{
			Sources.Add({ Plugin->GetName(), Plugin->GetBaseDir() });
		}
#if WITH_DEV_AUTOMATION_TESTS
		++ScanRequests;
#endif
		Controller->Request(MoveTemp(Sources));
	}

	TArray<TSharedRef<IPlugin>> GetSourcePlugins() const
	{
		TArray<TSharedRef<IPlugin>> Plugins = IPluginManager::Get().GetEnabledPlugins();
		// A plugin can be enabled without being mounted, and only a mount-state change triggers a rescan.
		Plugins.RemoveAll([](const TSharedRef<IPlugin>& Plugin) { return !Plugin->IsMounted(); });
#if WITH_DEV_AUTOMATION_TESTS
		Plugins.RemoveAll([this](const TSharedRef<IPlugin>& Plugin) { return TestExcludedPlugins.Contains(Plugin->GetName()); });
#endif
		return Plugins;
	}

	bool Tick(float)
	{
		TryPublish();
		return true;
	}

	/** Leads the skill body with its file path, which is what lets an agent read the files the body links beside it. */
	static FString MakeInstructions(const UE::AgentCapability::FCapability& Skill)
	{
		return FString::Printf(TEXT("Source file: %s\nResolve relative Markdown links against this file's directory and read linked files from disk as needed.\n\n"), *FPaths::ConvertRelativePathToFull(Skill.SourceFile)) + Skill.Instructions;
	}

	/** Publishes a finished scan. An incomplete scan publishes what it read; its warnings say what was skipped. */
	bool TryPublish()
	{
		UE::AgentCapability::FPluginSkillScanResult Result;
		if (!Controller->Poll(Result))
		{
			return false;
		}

		TArray<UE::ToolsetRegistry::FAgentSkillSnapshot> Records;
		for (UE::AgentCapability::FCapability& Skill : Result.Capabilities)
		{
			Records.Add({ MoveTemp(Skill.Id), MoveTemp(Skill.Description), MakeInstructions(Skill) });
		}

		// A rescan follows every plugin mount change, so a warning is logged when it first appears, not on every scan.
		TSet<FString> Warnings;
		for (FString& Warning : Result.Warnings)
		{
			if (!LoggedWarnings.Contains(Warning))
			{
				UE_LOGF(LogAgentMarkdownSkills, Warning, "%ls", *Warning);
			}

			Warnings.Add(MoveTemp(Warning));
		}

		LoggedWarnings = MoveTemp(Warnings);

		UE::ToolsetRegistry::ReplaceAgentSkillSnapshot(MoveTemp(Records));
		return true;
	}

	/** Waits for the scans in flight and publishes the newest result, so a read that arrives first gets a complete answer. */
	void PublishNow()
	{
		check(IsInGameThread());
		while (Controller && Controller->IsBusy())
		{
			Controller->CompleteCurrentTask();
			TryPublish();
		}
	}

	void Stop()
	{
		check(IsInGameThread());
		if (bStopped)
		{
			return;
		}

		bStopped = true;
		UE::ToolsetRegistry::SetAgentSkillSnapshotPublisher({});
		UE::ToolsetRegistry::RemoveAgentSkillSnapshot();
		FCoreDelegates::OnPreExit.Remove(ExitHandle);
		IPluginManager::Get().OnPluginMountStateChanged().Remove(MountStateHandle);
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		if (RefreshCommand)
		{
			IConsoleManager::Get().UnregisterConsoleObject(RefreshCommand);
			RefreshCommand = nullptr;
		}

		Controller->Shutdown();
		Controller.Reset();
	}

	TUniquePtr<UE::AgentMarkdownSkills::Private::FScanController> Controller;
	FDelegateHandle MountStateHandle;
	FDelegateHandle ExitHandle;
	FTSTicker::FDelegateHandle TickerHandle;
	IConsoleObject* RefreshCommand = nullptr;
	/** Warnings of the last published scan. */
	TSet<FString> LoggedWarnings;
	bool bStopped = false;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FMarkdownCodeOnlyUnmountTest;
	TSet<FString> TestExcludedPlugins;
	int32 ScanRequests = 0;
#endif
};

IMPLEMENT_MODULE(FAgentMarkdownSkillsModule, AgentMarkdownSkills)

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarkdownCodeOnlyUnmountTest, "AIAssistant.AgentMarkdownSkills.CodeOnlyUnmount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMarkdownCodeOnlyUnmountTest::RunTest(const FString& Parameters)
{
	FAgentMarkdownSkillsModule& Module = FModuleManager::GetModuleChecked<FAgentMarkdownSkillsModule>(TEXT("AgentMarkdownSkills"));
	// A host may deny Markdown IDs through the path permission list, which would hide the fixture skill.
	FPathPermissionList SavedPermissions = UAgentSkillToolset::GetSkillPathPermissionList();
	UAgentSkillToolset::SetSkillPathPermissionList() = FPathPermissionList();
	// Keep scan-error assertions independent of other enabled plugins' skill content.
	const TSet<FString> SavedTestExcludedPlugins = Module.TestExcludedPlugins;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		Module.TestExcludedPlugins.Add(Plugin->GetName());
	}
	ON_SCOPE_EXIT
	{
		Module.TestExcludedPlugins = SavedTestExcludedPlugins;
		UAgentSkillToolset::SetSkillPathPermissionList() = MoveTemp(SavedPermissions);
		Module.Refresh();
	};
	// Start from a published set, so a read below cannot trigger the wait for a first publication.
	Module.Refresh();
	Module.PublishNow();
	for (bool bContent : { false, true })
	{
		const FString Name = TEXT("MarkdownUnmount") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::AutomationTransientDir(), Name));
		const FString DescriptorPath = FPaths::Combine(Root, Name + TEXT(".uplugin"));
		const FString Bundle = FPaths::Combine(Root, TEXT("skills/test"));
		const FString Id = FString::Printf(TEXT("skill://%s/test"), *Name);
		IPluginManager& Plugins = IPluginManager::Get();
		int32 MountNotifications = 0;
		int32 UnmountNotifications = 0;
		const FDelegateHandle StateHandle = Plugins.OnPluginMountStateChanged().AddLambda([this, &Name, &MountNotifications, &UnmountNotifications](IPlugin& Plugin)
		{
			if (Plugin.GetName() == Name)
			{
				if (Plugin.IsMounted())
				{
					++MountNotifications;
				}
				else
				{
					++UnmountNotifications;
				}
				TestEqual(TEXT("Explicit mount state agrees with enabled state during notification"), Plugin.IsEnabled(), Plugin.IsMounted());
			}
		});
		auto CheckLegacyEvent = [this, &Name, bContent](IPlugin& Plugin)
		{
			if (Plugin.GetName() == Name)
			{
				TestTrue(TEXT("Code-only mounts and unmounts do not notify legacy listeners"), bContent);
			}
		};
		const FDelegateHandle LegacyMount = Plugins.OnNewPluginMounted().AddLambda(CheckLegacyEvent);
		const FDelegateHandle LegacyUnmount = Plugins.OnPluginUnmounted().AddLambda(CheckLegacyEvent);
		ON_SCOPE_EXIT
		{
			Plugins.OnNewPluginMounted().Remove(LegacyMount);
			Plugins.OnPluginUnmounted().Remove(LegacyUnmount);
			Plugins.OnPluginMountStateChanged().Remove(StateHandle);
			Plugins.UnmountExplicitlyLoadedPlugin(Name, nullptr);
			Plugins.RemoveFromPluginsList(DescriptorPath);
			Module.PublishNow();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		};
		FPluginDescriptor Descriptor;
		Descriptor.bExplicitlyLoaded = true;
		Descriptor.bCanContainContent = bContent;
		FText Failure;
		if (!TestTrue(TEXT("Fixture directory"), IFileManager::Get().MakeDirectory(*Bundle, true))
			|| !TestTrue(TEXT("Fixture descriptor"), Descriptor.Save(DescriptorPath, Failure))
			|| !TestTrue(TEXT("Fixture skill"), FFileHelper::SaveStringToFile(TEXT("---\nname: test\ndescription: Unmount fixture\n---\nUnmount body"), *FPaths::Combine(Bundle, TEXT("SKILL.md"))))
			|| !TestTrue(TEXT("Plugin registered"), Plugins.AddToPluginsList(DescriptorPath, &Failure))
			|| !TestTrue(TEXT("Plugin mounted"), Plugins.MountExplicitlyLoadedPlugin(Name)))
		{
			return false;
		}
		TestFalse(TEXT("A mounted plugin's skill is not readable before its scan is published"), UAgentSkillToolset::GetSkills({ Id }).Contains(Id));
		Module.Controller->CompleteCurrentTask();
		TestFalse(TEXT("Worker completion alone does not publish"), UAgentSkillToolset::GetSkills({ Id }).Contains(Id));
		Module.Tick(0);
		Module.PublishNow();
		auto IsFixtureInstructions = [](const FString& Instructions)
		{
			return Instructions.StartsWith(TEXT("Source file: ")) && Instructions.Contains(TEXT("/skills/test/SKILL.md\n")) && Instructions.EndsWith(TEXT("\n\nUnmount body"));
		};
		TestTrue(TEXT("Mounted plugin publishes skill with its file path"), IsFixtureInstructions(UAgentSkillToolset::GetSkills({ Id }).FindRef(Id).Instructions));
		TestEqual(TEXT("Published skill is listed with its description"), UAgentSkillToolset::ListSkills().FindRef(Id), FString(TEXT("Unmount fixture")));
		UE::ToolsetRegistry::RemoveAgentSkillSnapshot();
		Module.Refresh();
		TestTrue(TEXT("A read before any publication waits for the scan"), UAgentSkillToolset::GetSkills({ Id }).Contains(Id));
		if (!bContent)
		{
			const int32 RequestsBeforeRepeat = Module.ScanRequests;
			TestTrue(TEXT("Repeated code-only mount succeeds"), Plugins.MountExplicitlyLoadedPlugin(Name));
			TestEqual(TEXT("Repeated mount does not restart discovery"), Module.ScanRequests, RequestsBeforeRepeat);
		}
		TestEqual(TEXT("One mount notification"), MountNotifications, 1);
		const FString InvalidBundle = FPaths::Combine(Root, TEXT("skills/invalid"));
		TestTrue(TEXT("Invalid bundle directory"), IFileManager::Get().MakeDirectory(*InvalidBundle, true));
		TestTrue(TEXT("Invalid bundle file"), FFileHelper::SaveStringToFile(TEXT("invalid metadata"), *FPaths::Combine(InvalidBundle, TEXT("SKILL.md"))));
		AddExpectedError(TEXT("invalid metadata or name/directory mismatch"), EAutomationExpectedErrorFlags::Contains, 1);
		Module.Refresh();
		TestTrue(TEXT("Published skill stays readable during a rescan"), UAgentSkillToolset::GetSkills({ Id }).Contains(Id));
		Module.PublishNow();
		// The expected error above allows one occurrence, so a rescan that repeated the warning would fail here.
		Module.Refresh();
		Module.PublishNow();
		TestTrue(TEXT("Skipping an invalid bundle keeps the valid one listed"), UAgentSkillToolset::ListSkills().Contains(Id));
		TestFalse(TEXT("Invalid bundle is not listed"), UAgentSkillToolset::ListSkills().Contains(FString::Printf(TEXT("skill://%s/invalid"), *Name)));
		TestTrue(TEXT("Remove invalid bundle"), IFileManager::Get().DeleteDirectory(*InvalidBundle, false, true));
		Module.Refresh();
		Module.PublishNow();
		TestTrue(TEXT("Valid bundle is still readable after the next scan"), UAgentSkillToolset::GetSkills({ Id }).Contains(Id));
		TestTrue(TEXT("Plugin unmount succeeds"), Plugins.UnmountExplicitlyLoadedPlugin(Name, &Failure));
		TestEqual(TEXT("One unmount notification"), UnmountNotifications, 1);
		TestFalse(TEXT("Plugin disabled after unmount returns"), Plugins.FindPlugin(Name)->IsEnabled());
		TestFalse(TEXT("Plugin unmounted after unmount returns"), Plugins.FindPlugin(Name)->IsMounted());
		TestTrue(TEXT("Unmount immediately revokes the published skill"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
		Module.PublishNow();
		TestFalse(TEXT("Unmounted plugin cannot be republished"), UAgentSkillToolset::ListSkills().Contains(Id));
		TestTrue(TEXT("Plugin remount succeeds"), Plugins.MountExplicitlyLoadedPlugin(Name));
		TestEqual(TEXT("Exactly one new mount notification on remount"), MountNotifications, 2);
		Module.PublishNow();
		TestTrue(TEXT("Remounted plugin republishes skill"), IsFixtureInstructions(UAgentSkillToolset::GetSkills({ Id }).FindRef(Id).Instructions));
		TestTrue(TEXT("Remounted plugin unmount succeeds"), Plugins.UnmountExplicitlyLoadedPlugin(Name, &Failure));
		TestEqual(TEXT("Exactly one new unmount notification"), UnmountNotifications, 2);
	}
	return true;
}
#endif
