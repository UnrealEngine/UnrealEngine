// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Misc/ScopeExit.h"
#include "Tools/Viewport/CharacterEditViewportProfileTool.h"
#include "Tools/Viewport/CharacterViewportDebugSettings.h"
#include "Tools/Viewport/ICharacterViewportProfileController.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

namespace UE::Character::Private
{
	static const FName FacePartName(TEXT("Face"));
	static const FName BodyPartName(TEXT("Body"));

	static TArray<FCharacterViewportDebugPartDefinition> MakeDefaultDebugParts()
	{
		TArray<FCharacterViewportDebugPartDefinition> Parts;
		FCharacterViewportDebugPartDefinition& Face = Parts.AddDefaulted_GetRef();
		Face.Name = FacePartName;
		Face.DisplayName = FText::FromString(TEXT("Face"));
		Face.DefaultSettings.BoneColor = FLinearColor(0.95f, 0.75f, 0.2f);

		FCharacterViewportDebugPartDefinition& Body = Parts.AddDefaulted_GetRef();
		Body.Name = BodyPartName;
		Body.DisplayName = FText::FromString(TEXT("Body"));
		Body.DefaultSettings.BoneColor = FLinearColor(0.2f, 0.8f, 1.0f);
		return Parts;
	}

	static const FCharacterViewportDebugPartSettings& GetDebugPartSettings(
		const FCharacterViewportDebugSettings& InSettings, FName InPartName)
	{
		return InSettings.Parts.FindChecked(InPartName);
	}

	class FScopedViewportDebugTestTransactionBuffer
	{
	public:
		FScopedViewportDebugTestTransactionBuffer()
		{
			if (GEditor == nullptr || GEditor->Trans.Get() == nullptr || GEditor->Trans->IsActive() || GIsTransacting)
			{
				return;
			}

			OriginalBuffer.Reset(GEditor->Trans.Get());
			TestBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->SetFlags(RF_Transient);
			TestBuffer->Initialize(1024 * 1024);
			GEditor->Trans = TestBuffer.Get();
			bInstalled = true;
		}

		~FScopedViewportDebugTestTransactionBuffer()
		{
			if (bInstalled && GEditor != nullptr)
			{
				GEditor->Trans = OriginalBuffer.Get();
			}
		}

		bool IsValid() const
		{
			return bInstalled;
		}

	private:
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		bool bInstalled = false;
	};

	class FViewportDebugTestController final : public ICharacterViewportProfileController
	{
	public:
		virtual void ApplyViewportProfile(const FCharacterEditViewportProfile& InProfile) override
		{
			LastProfile = InProfile;
			bHasProfileChanges = false;
			++NumProfileApplications;
		}

		virtual void ApplyShowFlagOverrides(const TArray<FEngineShowFlagsSetting>&) override
		{
		}

		virtual bool ResetShowFlagOverrides(const TArray<FEngineShowFlagsSetting>&) override
		{
			return false;
		}

		virtual bool TryGetEffectiveShowFlag(const FString&, bool&) const override
		{
			return false;
		}

		virtual void SetShowFlagOverrideChangedCallback(TFunction<void(const FString&, bool)>) override
		{
		}

		virtual bool HasViewportProfileChanges(const FCharacterEditViewportProfile& InProfile, int32 InTextureStreamingBoost) const override
		{
			return bHasProfileChanges || !FPostProcessSettings::StaticStruct()->CompareScriptStruct(
				&LastProfile.PostProcessSettings, &InProfile.PostProcessSettings, PPF_None);
		}

		virtual void SetPostProcessSettings(const FPostProcessSettings& InSettings) override
		{
			LastProfile.PostProcessSettings = InSettings;
			++NumPostProcessApplications;
		}

		virtual void SetTextureStreamingBoost(int32 InBoost) override
		{
			StreamingBoost = InBoost;
		}

		virtual void RestoreViewportSettings() override
		{
			++NumViewportRestores;
		}

		virtual void ApplyDebugSettings(const FCharacterViewportDebugSettings& InSettings) override
		{
			LastDebugSettings = InSettings;
			++NumDebugApplications;
		}

		virtual void RestoreDebugSettings() override
		{
			++NumDebugRestores;
		}

		virtual bool IsDebugPartAvailable(FName) const override
		{
			return true;
		}

		virtual bool AreGlobalBonesEnabled() const override
		{
			return false;
		}

		bool bHasProfileChanges = false;
		FCharacterEditViewportProfile LastProfile;
		FCharacterViewportDebugSettings LastDebugSettings;
		int32 StreamingBoost = 0;
		int32 NumProfileApplications = 0;
		int32 NumPostProcessApplications = 0;
		int32 NumViewportRestores = 0;
		int32 NumDebugApplications = 0;
		int32 NumDebugRestores = 0;
	};

	static TStrongObjectPtr<UCharacterViewportProfileConfig> MakeViewportDebugTestConfig()
	{
		TStrongObjectPtr<UCharacterViewportProfileConfig> Config(NewObject<UCharacterViewportProfileConfig>());
		FCharacterEditViewportProfile& DefaultProfile = Config->Profiles.AddDefaulted_GetRef();
		DefaultProfile.ProfileName = "Default";
		DefaultProfile.PostProcessSettings.bOverride_BloomIntensity = true;
		DefaultProfile.PostProcessSettings.BloomIntensity = 0.0f;
		Config->DefaultProfileName = DefaultProfile.ProfileName;

		FCharacterEditViewportProfile& ReducedProfile = Config->Profiles.AddDefaulted_GetRef();
		ReducedProfile.ProfileName = "Reduced";
		ReducedProfile.bOverrideScreenPercentage = true;
		ReducedProfile.ScreenPercentage = 70;
		ReducedProfile.PostProcessSettings.bOverride_BloomIntensity = true;
		ReducedProfile.PostProcessSettings.BloomIntensity = 0.5f;
		return Config;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportDebugPartDefinitionsTest,
	"CharacterEditTools.ViewportDebug.ConfigurableParts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportDebugPartDefinitionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;

	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportDebugTestConfig();
	{
		const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
		FCharacterEditViewportProfileToolInitParams Params;
		Params.Config = Config.Get();
		TestTrue(TEXT("Initialize with no configured debug parts"), Tool->Initialize(Params));
		TestTrue(TEXT("Default initialization has no invented parts"), Tool->GetDebugParts().IsEmpty());
		TestTrue(TEXT("Default initialization has an empty settings map"), Tool->GetDebugSettings().Parts.IsEmpty());
		Tool->ResetDebugSettings();
		TestTrue(TEXT("Reset does not invent default parts"), Tool->GetDebugSettings().Parts.IsEmpty());
		TestFalse(TEXT("None is rejected as a setting key"), Tool->SetDebugPartSettings(NAME_None, FCharacterViewportDebugPartSettings()));
		TestFalse(TEXT("Unknown is rejected as a setting key"), Tool->SetDebugPartSettings(FName(TEXT("Unknown")), FCharacterViewportDebugPartSettings()));
		Tool->Shutdown();
	}

	auto ExpectInvalidDefinitions = [this, &Config](const TArray<FCharacterViewportDebugPartDefinition>& InParts, const TCHAR* InDescription)
	{
		const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
		FCharacterEditViewportProfileToolInitParams Params;
		Params.Config = Config.Get();
		Config->DebugParts = InParts;
		TestFalse(InDescription, Tool->Initialize(Params));
		TestTrue(TEXT("Rejected definitions do not partially initialize the tool"), Tool->GetDebugParts().IsEmpty());
		Config->DebugParts = MakeDefaultDebugParts();
		TestTrue(TEXT("Definition validation failure leaves initialization available"), Tool->Initialize(Params));
		Tool->Shutdown();
	};

	FCharacterViewportDebugPartDefinition NoneDefinition;
	TArray<FCharacterViewportDebugPartDefinition> NoneDefinitions;
	NoneDefinitions.Add(NoneDefinition);
	ExpectInvalidDefinitions(NoneDefinitions, TEXT("Initialization rejects a None debug-part name"));
	TArray<FCharacterViewportDebugPartDefinition> DuplicateDefinitions;
	FCharacterViewportDebugPartDefinition DuplicateA;
	DuplicateA.Name = FName(TEXT("Duplicate"));
	DuplicateDefinitions.Add(DuplicateA);
	DuplicateDefinitions.Add(DuplicateA);
	ExpectInvalidDefinitions(DuplicateDefinitions, TEXT("Initialization rejects duplicate debug-part names"));

	FScopedViewportDebugTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FCharacterViewportDebugPartDefinition Third;
	Third.Name = FName(TEXT("Accessory"));
	Third.DisplayName = FText::FromString(TEXT("Accessory Preview"));
	Third.DefaultSettings.bShowVertices = true;
	Third.DefaultSettings.BoneSize = 8.0f;
	Third.DefaultSettings.BoneColor = FLinearColor(std::numeric_limits<float>::quiet_NaN(), -2.0f, 3.0f, 0.0f);
	Third.DefaultSettings.AxesLength = std::numeric_limits<float>::infinity();
	TArray<FCharacterViewportDebugPartDefinition> Definitions;
	Definitions.Add(Third);
	Definitions.Append(MakeDefaultDebugParts());

	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Config->DebugParts = Definitions;
	if (!TestTrue(TEXT("Initialize configurable arbitrary debug-part definitions"), Tool->Initialize(Params)))
	{
		return false;
	}
	const TConstArrayView<FCharacterViewportDebugPartDefinition> InitializedParts = Tool->GetDebugParts();
	TestEqual(TEXT("Definition count preserves all configured targets"), InitializedParts.Num(), 3);
	if (InitializedParts.Num() != 3)
	{
		return false;
	}
	TestEqual(TEXT("Definitions preserve custom order"), InitializedParts[0].Name, FName(TEXT("Accessory")));
	TestEqual(TEXT("Definitions preserve the custom display label"), InitializedParts[0].DisplayName.ToString(), FString(TEXT("Accessory Preview")));
	TestEqual(TEXT("Face remains in its configured position"), InitializedParts[1].Name, FacePartName);
	TestEqual(TEXT("Body remains in its configured position"), InitializedParts[2].Name, BodyPartName);
	TestTrue(TEXT("Configured initial flags are applied"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).bShowVertices);
	TestEqual(TEXT("Configured defaults are sanitized during initialization"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).BoneSize, 5.0f);
	TestEqual(TEXT("Invalid default color channels use generic fallback values"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).BoneColor, FLinearColor(1.0f, 0.0f, 1.0f));
	TestEqual(TEXT("Non-finite default axes use generic defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).AxesLength, 2.0f);
	TestEqual(TEXT("Initialization does not sanitize the authored config in place"), Config->DebugParts[0].DefaultSettings.BoneSize, 8.0f);
	TestTrue(TEXT("Initialization preserves authored non-finite color values"), FMath::IsNaN(Config->DebugParts[0].DefaultSettings.BoneColor.R));

	FCharacterViewportDebugPartSettings EditedSettings;
	EditedSettings.bShowVertices = false;
	EditedSettings.BoneSize = 0.25f;
	TestTrue(TEXT("An arbitrary configured slot accepts edits"), Tool->SetDebugPartSettings(FName(TEXT("Accessory")), EditedSettings));
	TestTrue(TEXT("Preview edits leave configured flags unchanged"), Config->DebugParts[0].DefaultSettings.bShowVertices);
	TestEqual(TEXT("Preview edits leave configured size unchanged"), Config->DebugParts[0].DefaultSettings.BoneSize, 8.0f);
	TestFalse(TEXT("An unconfigured key remains rejected"), Tool->SetDebugPartSettings(FName(TEXT("Hands")), EditedSettings));
	Tool->ResetDebugSettings();
	TestTrue(TEXT("Reset restores configured boolean defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).bShowVertices);
	TestEqual(TEXT("Reset restores the sanitized configured bone size"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).BoneSize, 5.0f);
	TestEqual(TEXT("Reset restores sanitized configured color"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).BoneColor, FLinearColor(1.0f, 0.0f, 1.0f));

	TestEqual(TEXT("Reset leaves authored defaults unchanged"), Config->DebugParts[0].DefaultSettings.BoneSize, 8.0f);
	Config->DebugParts[0].Name = FName(TEXT("MutatedInput"));
	Config->DebugParts[0].DefaultSettings.BoneSize = 0.75f;
	TestEqual(TEXT("Initialized definitions are copied from config"), Tool->GetDebugParts()[0].Name, FName(TEXT("Accessory")));
	TestTrue(TEXT("Edit before resetting after config changes"), Tool->SetDebugPartSettings(FName(TEXT("Accessory")), EditedSettings));
	Tool->ResetDebugSettings();
	TestEqual(TEXT("Reset uses the defaults captured at initialization"), GetDebugPartSettings(Tool->GetDebugSettings(), FName(TEXT("Accessory"))).BoneSize, 5.0f);
	TestFalse(TEXT("Config changes do not add targets to an initialized tool"), Tool->GetDebugSettings().Parts.Contains(FName(TEXT("MutatedInput"))));
	TestEqual(TEXT("Definitions remain ordered after settings reset"), Tool->GetDebugParts()[2].Name, BodyPartName);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportDebugLifecycleTest, "CharacterEditTools.ViewportDebug.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportDebugLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	FScopedViewportDebugTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportDebugTestController FirstController;
	FViewportDebugTestController SecondController;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportDebugTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Config->DebugParts = MakeDefaultDebugParts();
	if (!TestTrue(TEXT("Initialize unified tool with valid config"), Tool->Initialize(Params)))
	{
		return false;
	}
	TestEqual(TEXT("Tool retains its profile name"), Tool->ToolName, FName("ViewportProfile"));
	TestFalse(TEXT("Initialization is one-shot"), Tool->Initialize(Params));
	TestFalse(TEXT("Initially detached"), Tool->HasViewportController());
	Tool->SetViewportController(&FirstController);
	TestTrue(TEXT("Controller attaches"), Tool->HasViewportController());
	TestEqual(TEXT("Attach applies profile settings"), FirstController.NumProfileApplications, 1);
	TestEqual(TEXT("Attach applies initial debug settings"), FirstController.NumDebugApplications, 1);

	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits]()
	{
		++NumCommits;
	});
	FCharacterViewportDebugPartSettings FaceSettings;
	FaceSettings.bShowBones = true;
	FaceSettings.BoneSize = -3.0f;
	FaceSettings.bUseMultiColoredBones = true;
	FaceSettings.BoneColor = FLinearColor(std::numeric_limits<float>::quiet_NaN(), -2.0f, 3.0f, 0.0f);
	FaceSettings.AxesLength = std::numeric_limits<float>::quiet_NaN();
	FaceSettings.AxesThickness = std::numeric_limits<float>::infinity();
	FaceSettings.VertexSize = 4.0f;
	TestTrue(TEXT("Set face settings"), Tool->SetDebugPartSettings(FacePartName, FaceSettings));
	TestTrue(TEXT("Face bone display preserved"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Negative bone size clamps to the minimum"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).BoneSize, 0.01f);
	TestTrue(TEXT("Multicolor choice is preserved"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bUseMultiColoredBones);
	TestEqual(TEXT("Non-finite color channels use defaults and finite channels clamp"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).BoneColor, FLinearColor(1.0f, 0.0f, 1.0f));
	TestEqual(TEXT("Face color edits preserve the body default"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).BoneColor, FLinearColor(0.2f, 0.8f, 1.0f));
	TestEqual(TEXT("Non-finite axes length falls back to default"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).AxesLength, 2.0f);
	TestEqual(TEXT("Infinite thickness falls back to default"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).AxesThickness, 0.0f);
	TestEqual(TEXT("Finite vertex size passes through"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).VertexSize, 4.0f);
	TestFalse(TEXT("Body settings remain independent"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowBones);
	TestTrue(TEXT("Controller receives face settings"), GetDebugPartSettings(FirstController.LastDebugSettings, FacePartName).bShowBones);
	TestFalse(TEXT("Controller body settings remain independent"), GetDebugPartSettings(FirstController.LastDebugSettings, BodyPartName).bShowBones);
	TestEqual(TEXT("Debug changes never commit character state"), NumCommits, 0);
	TestFalse(TEXT("Unknown part is rejected"), Tool->SetDebugPartSettings(FName(TEXT("Unknown")), FaceSettings));

	Tool->SetViewportController(&SecondController);
	TestEqual(TEXT("Replacing controller restores the old viewport"), FirstController.NumDebugRestores, 1);
	TestTrue(TEXT("Replacement controller receives existing debug settings"), GetDebugPartSettings(SecondController.LastDebugSettings, FacePartName).bShowBones);
	Tool->SetViewportController(nullptr);
	TestEqual(TEXT("Detaching restores the current viewport debug state"), SecondController.NumDebugRestores, 1);
	TestFalse(TEXT("Detach clears controller"), Tool->HasViewportController());

	FCharacterViewportDebugPartSettings BodySettings;
	BodySettings.bShowVertices = true;
	BodySettings.BoneSize = 10.0f;
	BodySettings.AxesLength = 50.0f;
	BodySettings.AxesThickness = -1.0f;
	BodySettings.VertexSize = 0.0f;
	TestTrue(TEXT("Detached tool can update settings"), Tool->SetDebugPartSettings(BodyPartName, BodySettings));
	TestTrue(TEXT("Body vertex flag is stored"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowVertices);
	TestEqual(TEXT("Bone size uses the configured upper clamp"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).BoneSize, 5.0f);
	TestEqual(TEXT("Axes length uses the configured upper clamp"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).AxesLength, 20.0f);
	TestEqual(TEXT("Axes thickness uses the configured lower clamp"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).AxesThickness, 0.0f);
	TestEqual(TEXT("Vertex size uses the configured lower clamp"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).VertexSize, 1.0f);
	Tool->ResetDebugSettings();
	TestFalse(TEXT("Reset clears body flags"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowVertices);
	TestFalse(TEXT("Reset clears face flags"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	Tool->ResetDebugSettings();

	Tool->SetViewportController(&FirstController);
	TestTrue(TEXT("Reattachment reapplies current debug settings"), !GetDebugPartSettings(FirstController.LastDebugSettings, FacePartName).bShowBones
		&& !GetDebugPartSettings(FirstController.LastDebugSettings, BodyPartName).bShowVertices);
	Tool->Shutdown();
	TestEqual(TEXT("Shutdown restores the attached viewport debug state"), FirstController.NumDebugRestores, 2);
	const int32 NumApplicationsAtShutdown = FirstController.NumDebugApplications;
	Tool->PostEditUndo();
	TestEqual(TEXT("Late undo cannot reach the expired controller"), FirstController.NumDebugApplications, NumApplicationsAtShutdown);
	TestEqual(TEXT("No lifecycle operation commits state"), NumCommits, 0);
	Tool->SetViewportController(&SecondController);
	TestFalse(TEXT("Shutdown tool cannot attach again"), Tool->HasViewportController());
	TestFalse(TEXT("Shutdown tool cannot edit"), Tool->SetDebugPartSettings(FacePartName, FaceSettings));
	TestFalse(TEXT("Shutdown tool cannot restart"), Tool->Initialize(Params));
	Tool->Shutdown();
	TestEqual(TEXT("Shutdown is idempotent"), FirstController.NumDebugRestores, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportDebugUndoTest, "CharacterEditTools.ViewportDebug.UndoRedo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportDebugUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	if (!TestNotNull(TEXT("Editor transaction host available"), GEditor))
	{
		return false;
	}
	FScopedViewportDebugTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}

	FViewportDebugTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportDebugTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Config->DebugParts = MakeDefaultDebugParts();
	if (!TestTrue(TEXT("Initialize unified tool"), Tool->Initialize(Params)))
	{
		return false;
	}
	Tool->SetViewportController(&Controller);
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits]()
	{
		++NumCommits;
	});

	FCharacterViewportDebugPartSettings FaceSettings;
	FaceSettings.bShowNormals = true;
	FaceSettings.BoneSize = 0.5f;
	FaceSettings.BoneColor = FLinearColor::Red;
	FaceSettings.bUseMultiColoredBones = true;
	TestTrue(TEXT("Edit face settings"), Tool->SetDebugPartSettings(FacePartName, FaceSettings));
	FCharacterViewportDebugPartSettings BodySettings;
	BodySettings.bShowTangents = true;
	BodySettings.VertexSize = 5.0f;
	BodySettings.BoneColor = FLinearColor::Green;
	TestTrue(TEXT("Edit body settings"), Tool->SetDebugPartSettings(BodyPartName, BodySettings));
	TestTrue(TEXT("Both parts are present before undo"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowNormals && GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowTangents);

	TestTrue(TEXT("Undo body edit"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo does not change debug target count"), Tool->GetDebugParts().Num(), 2);
	TestEqual(TEXT("Undo does not change configured target order"), Tool->GetDebugParts()[0].Name, FacePartName);
	TestTrue(TEXT("Undo preserves face settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowNormals);
	TestFalse(TEXT("Undo restores body settings independently"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowTangents);
	TestTrue(TEXT("Undo reapplies restored viewport state"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).bShowNormals);
	TestFalse(TEXT("Undo viewport state clears body edit"), GetDebugPartSettings(Controller.LastDebugSettings, BodyPartName).bShowTangents);
	TestEqual(TEXT("Undo restores body default bone color"), GetDebugPartSettings(Controller.LastDebugSettings, BodyPartName).BoneColor, FLinearColor(0.2f, 0.8f, 1.0f));
	TestEqual(TEXT("Undo preserves face custom bone color"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).BoneColor, FLinearColor::Red);
	TestTrue(TEXT("Undo preserves face multicolor choice"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).bUseMultiColoredBones);
	TestTrue(TEXT("Redo body edit"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo restores body settings"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowTangents);
	TestEqual(TEXT("Redo restores body custom bone color"), GetDebugPartSettings(Controller.LastDebugSettings, BodyPartName).BoneColor, FLinearColor::Green);

	Tool->ResetDebugSettings();
	TestFalse(TEXT("Reset clears both parts"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowNormals || GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowTangents);
	TestFalse(TEXT("Reset disables multicolor bones"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).bUseMultiColoredBones);
	TestEqual(TEXT("Reset restores face default bone color"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).BoneColor, FLinearColor(0.95f, 0.75f, 0.2f));
	TestEqual(TEXT("Reset restores body default bone color"), GetDebugPartSettings(Controller.LastDebugSettings, BodyPartName).BoneColor, FLinearColor(0.2f, 0.8f, 1.0f));
	TestTrue(TEXT("Undo reset"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo reset does not make definitions transactional"), Tool->GetDebugParts()[1].Name, BodyPartName);
	TestTrue(TEXT("Undo reset restores face settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowNormals);
	TestTrue(TEXT("Undo reset restores body settings"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowTangents);
	TestTrue(TEXT("Undo reset reapplies state to the controller"), GetDebugPartSettings(Controller.LastDebugSettings, BodyPartName).bShowTangents);
	TestTrue(TEXT("Undo reset restores multicolor bones"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).bUseMultiColoredBones);
	TestEqual(TEXT("Undo reset restores face custom bone color"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).BoneColor, FLinearColor::Red);
	TestEqual(TEXT("Undo reset restores body custom bone color"), GetDebugPartSettings(Controller.LastDebugSettings, BodyPartName).BoneColor, FLinearColor::Green);
	TestTrue(TEXT("Redo reset"), GEditor->RedoTransaction());
	TestFalse(TEXT("Redo reset restores defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowNormals || GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).bShowTangents);
	TestEqual(TEXT("Edit, undo, redo, and reset never commit"), NumCommits, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportDebugIsolationTest, "CharacterEditTools.ViewportDebug.Isolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportDebugIsolationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	if (!TestNotNull(TEXT("Editor transaction host available"), GEditor))
	{
		return false;
	}
	FScopedViewportDebugTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}

	FViewportDebugTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportDebugTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Config->DebugParts = MakeDefaultDebugParts();
	if (!TestTrue(TEXT("Initialize unified tool"), Tool->Initialize(Params)))
	{
		return false;
	}
	Tool->SetViewportController(&Controller);
	TArray<FName> Events;
	Tool->OnChanged.AddLambda([&Events]()
	{
		Events.Add("Changed");
	});
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&Events, &NumCommits]()
	{
		Events.Add("Committed");
		++NumCommits;
	});

	FPostProcessSettings PreviewSettings = Tool->GetPostProcessSettings();
	PreviewSettings.BloomIntensity = 2.5f;
	Tool->SetPostProcessSettings(PreviewSettings);
	TestEqual(TEXT("Preview post process reaches the controller"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Preview edit does not change authored default"), Config->Profiles[0].PostProcessSettings.BloomIntensity, 0.0f);
	Controller.bHasProfileChanges = true;
	Events.Reset();

	FCharacterViewportDebugPartSettings FaceSettings;
	FaceSettings.bShowBones = true;
	FaceSettings.BoneSize = 0.25f;
	TestTrue(TEXT("Debug edit succeeds"), Tool->SetDebugPartSettings(FacePartName, FaceSettings));
	TestTrue(TEXT("Debug edit reaches the controller"), GetDebugPartSettings(Controller.LastDebugSettings, FacePartName).bShowBones);
	TestFalse(TEXT("Debug edits preserve configured bone visibility"), Config->DebugParts[0].DefaultSettings.bShowBones);
	TestEqual(TEXT("Debug edit preserves selected profile"), Tool->GetActiveProfileName(), FName("Default"));
	TestEqual(TEXT("Debug edit preserves preview post process"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestEqual(TEXT("Debug edit preserves authored profile data"), Config->Profiles[0].PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Debug edit does not commit character state"), NumCommits, 0);
	Tool->ResetDebugSettings();
	TestFalse(TEXT("Debug reset restores defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Debug reset preserves selected profile"), Tool->GetActiveProfileName(), FName("Default"));
	TestEqual(TEXT("Debug reset preserves preview post process"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestEqual(TEXT("Debug reset preserves authored profile data"), Config->Profiles[0].PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Debug reset does not commit character state"), NumCommits, 0);
	TestTrue(TEXT("Undo debug reset"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo debug reset restores edited debug settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Debug undo preserves selected profile"), Tool->GetActiveProfileName(), FName("Default"));
	TestEqual(TEXT("Debug undo preserves preview post process"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestEqual(TEXT("Debug undo preserves authored profile data"), Config->Profiles[0].PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Debug undo does not commit character state"), NumCommits, 0);
	TestTrue(TEXT("Redo debug reset"), GEditor->RedoTransaction());
	TestFalse(TEXT("Redo debug reset restores defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Debug redo preserves selected profile"), Tool->GetActiveProfileName(), FName("Default"));
	TestEqual(TEXT("Debug redo preserves preview post process"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestEqual(TEXT("Debug redo preserves authored profile data"), Config->Profiles[0].PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Debug redo does not commit character state"), NumCommits, 0);
	TestEqual(TEXT("Debug edit, reset, undo, and redo emit no commits"), NumCommits, 0);
	TestEqual(TEXT("Debug edits and undo do not reapply the viewport profile"), Controller.NumProfileApplications, 1);
	TestTrue(TEXT("Debug edits and undo preserve native viewport changes"), Controller.bHasProfileChanges);
	TestTrue(TEXT("Undo debug reset again before profile switch"), GEditor->UndoTransaction());
	TestTrue(TEXT("Edited debug settings are restored"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("All debug undo/redo preserves authored profile data"), Config->Profiles[0].PostProcessSettings.BloomIntensity, 0.0f);
	Events.Reset();

	TestTrue(TEXT("Switch to Reduced profile"), Tool->SetActiveProfile("Reduced"));
	TestEqual(TEXT("Profile switch loads authored post process"), Tool->GetPostProcessSettings().BloomIntensity, 0.5f);
	TestTrue(TEXT("Profile switch preserves debug settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestTrue(TEXT("Profile switch emits change then commit"), Events == TArray<FName>({ "Changed", "Committed" }));
	TestEqual(TEXT("Profile switch emits exactly one commit"), NumCommits, 1);
	Events.Reset();
	Tool->RefreshViewport();
	TestTrue(TEXT("Refresh preserves debug settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Refresh retains selected profile"), Tool->GetActiveProfileName(), FName("Reduced"));
	TestEqual(TEXT("Refresh retains selected profile post process"), Tool->GetPostProcessSettings().BloomIntensity, 0.5f);
	TestEqual(TEXT("Refresh does not change authored definitions"), Config->Profiles[1].PostProcessSettings.BloomIntensity, 0.5f);
	TestEqual(TEXT("Refresh is not a character commit"), NumCommits, 1);
	Events.Reset();

	TestTrue(TEXT("Undo profile switch"), GEditor->UndoTransaction());
	TestEqual(TEXT("Profile undo restores prior selection"), Tool->GetActiveProfileName(), FName("Default"));
	TestTrue(TEXT("Profile undo restores debug settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Profile undo restores preview post process"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestTrue(TEXT("Profile undo emits profile change and commit"), Events == TArray<FName>({ "Changed", "Committed" }));
	TestEqual(TEXT("Profile undo emits the existing commit"), NumCommits, 2);
	Events.Reset();
	TestTrue(TEXT("Redo profile switch"), GEditor->RedoTransaction());
	TestEqual(TEXT("Profile redo restores selection"), Tool->GetActiveProfileName(), FName("Reduced"));
	TestTrue(TEXT("Profile redo retains debug settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowBones);
	TestEqual(TEXT("Profile redo applies authored post process"), Tool->GetPostProcessSettings().BloomIntensity, 0.5f);
	TestTrue(TEXT("Profile redo emits profile change and commit"), Events == TArray<FName>({ "Changed", "Committed" }));
	TestEqual(TEXT("Profile redo emits the existing commit"), NumCommits, 3);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
