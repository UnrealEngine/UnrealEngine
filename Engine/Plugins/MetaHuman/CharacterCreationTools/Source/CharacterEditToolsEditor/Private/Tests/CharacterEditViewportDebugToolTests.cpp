// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/** The targets a host with a face and a body reports; their defaults come from MakeDefaultDebugParts. */
	static TArray<FCharacterViewportDebugPart> MakeDefaultHostParts()
	{
		TArray<FCharacterViewportDebugPart> Parts;
		Parts.Add({ FacePartName, FText::GetEmpty() });
		Parts.Add({ BodyPartName, FText::GetEmpty() });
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
	const FName AccessoryPartName(TEXT("Accessory"));
	const FName HairPartName(TEXT("Hair"));
	FCharacterViewportDebugPartDefinition Third;
	Third.Name = AccessoryPartName;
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
	if (!TestTrue(TEXT("Initialize with configured debug-part defaults"), Tool->Initialize(Params)))
	{
		return false;
	}
	TestTrue(TEXT("Configured defaults do not create targets"), Tool->GetDebugParts().IsEmpty());
	TestTrue(TEXT("Configured defaults do not create settings"), Tool->GetDebugSettings().Parts.IsEmpty());

	// The host reports Body, an unconfigured Hair groom and the Accessory; the configured Face is not present.
	TArray<FCharacterViewportDebugPart> HostParts;
	HostParts.Add({ BodyPartName, FText::FromString(TEXT("Host Body")) });
	HostParts.Add({ HairPartName, FText::FromString(TEXT("Hair Groom")) });
	HostParts.Add({ AccessoryPartName, FText::GetEmpty() });
	HostParts.Add({ NAME_None, FText::GetEmpty() });
	HostParts.Add({ HairPartName, FText::FromString(TEXT("Duplicate Hair")) });
	Tool->SetDebugParts(HostParts);

	const TArray<FCharacterViewportDebugPartDefinition>& ResolvedParts = Tool->GetDebugParts();
	TestEqual(TEXT("Empty and duplicate host names are skipped"), ResolvedParts.Num(), 3);
	if (ResolvedParts.Num() != 3)
	{
		return false;
	}
	TestEqual(TEXT("Targets follow host order"), ResolvedParts[0].Name, BodyPartName);
	TestEqual(TEXT("Unconfigured host targets are listed"), ResolvedParts[1].Name, HairPartName);
	TestEqual(TEXT("Configured host targets are listed"), ResolvedParts[2].Name, AccessoryPartName);
	TestFalse(TEXT("Configured entries absent from the host are not listed"), Tool->GetDebugSettings().Parts.Contains(FacePartName));
	TestEqual(TEXT("A configured label wins over the host label"), ResolvedParts[0].DisplayName.ToString(), FString(TEXT("Body")));
	TestEqual(TEXT("Unconfigured targets use the host label"), ResolvedParts[1].DisplayName.ToString(), FString(TEXT("Hair Groom")));
	TestEqual(TEXT("Configured labels apply to matching targets"), ResolvedParts[2].DisplayName.ToString(), FString(TEXT("Accessory Preview")));

	TestEqual(TEXT("Configured defaults apply by name"), GetDebugPartSettings(Tool->GetDebugSettings(), BodyPartName).BoneColor, FLinearColor(0.2f, 0.8f, 1.0f));
	TestEqual(TEXT("Unconfigured targets use generic defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), HairPartName).BoneColor, FLinearColor::White);
	TestTrue(TEXT("Configured initial flags are applied"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).bShowVertices);
	TestEqual(TEXT("Configured defaults are sanitized"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).BoneSize, 5.0f);
	TestEqual(TEXT("Invalid default color channels use generic fallback values"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).BoneColor, FLinearColor(1.0f, 0.0f, 1.0f));
	TestEqual(TEXT("Non-finite default axes use generic defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).AxesLength, 2.0f);
	TestEqual(TEXT("Resolution does not sanitize the authored config in place"), Config->DebugParts[0].DefaultSettings.BoneSize, 8.0f);
	TestTrue(TEXT("Resolution preserves authored non-finite color values"), FMath::IsNaN(Config->DebugParts[0].DefaultSettings.BoneColor.R));

	FCharacterViewportDebugPartSettings EditedSettings;
	EditedSettings.bShowVertices = false;
	EditedSettings.BoneSize = 0.25f;
	TestTrue(TEXT("A configured target accepts edits"), Tool->SetDebugPartSettings(AccessoryPartName, EditedSettings));
	TestTrue(TEXT("An unconfigured target accepts edits"), Tool->SetDebugPartSettings(HairPartName, EditedSettings));
	TestTrue(TEXT("Preview edits leave configured flags unchanged"), Config->DebugParts[0].DefaultSettings.bShowVertices);
	FCharacterViewportDebugPartSettings ReadSettings;
	TestTrue(TEXT("A known target's settings can be read"), Tool->GetDebugPartSettings(AccessoryPartName, ReadSettings));
	TestEqual(TEXT("The read settings match the last edit"), ReadSettings.BoneSize, 0.25f);
	ReadSettings.BoneSize = 3.0f;
	TestFalse(TEXT("An unknown target cannot be read"), Tool->GetDebugPartSettings(FacePartName, ReadSettings));
	TestEqual(TEXT("A failed read leaves the output unchanged"), ReadSettings.BoneSize, 3.0f);
	TestFalse(TEXT("A configured entry absent from the host is rejected"), Tool->SetDebugPartSettings(FacePartName, EditedSettings));
	TestFalse(TEXT("An unknown key remains rejected"), Tool->SetDebugPartSettings(FName(TEXT("Hands")), EditedSettings));

	// A re-assembly that keeps the accessory, drops the hair and adds the face.
	TArray<FCharacterViewportDebugPart> UpdatedHostParts;
	UpdatedHostParts.Add({ FacePartName, FText::GetEmpty() });
	UpdatedHostParts.Add({ AccessoryPartName, FText::GetEmpty() });
	Tool->SetDebugParts(UpdatedHostParts);
	TestEqual(TEXT("Updated targets replace the previous ones"), Tool->GetDebugParts().Num(), 2);
	TestFalse(TEXT("Removed targets drop their settings"), Tool->GetDebugSettings().Parts.Contains(HairPartName));
	TestEqual(TEXT("Remaining targets keep their edited settings"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).BoneSize, 0.25f);
	TestEqual(TEXT("Added targets start from their configured defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).BoneColor, FLinearColor(0.95f, 0.75f, 0.2f));

	Tool->ResetDebugSettings();
	TestTrue(TEXT("Reset restores configured boolean defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).bShowVertices);
	TestEqual(TEXT("Reset restores the sanitized configured bone size"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).BoneSize, 5.0f);
	TestEqual(TEXT("Reset leaves authored defaults unchanged"), Config->DebugParts[0].DefaultSettings.BoneSize, 8.0f);

	Config->DebugParts[0].DefaultSettings.BoneSize = 0.75f;
	TestTrue(TEXT("Edit before resetting after config changes"), Tool->SetDebugPartSettings(AccessoryPartName, EditedSettings));
	Tool->ResetDebugSettings();
	TestEqual(TEXT("Reset uses the defaults resolved by the last SetDebugParts"), GetDebugPartSettings(Tool->GetDebugSettings(), AccessoryPartName).BoneSize, 5.0f);

	Tool->SetDebugParts({});
	TestTrue(TEXT("Clearing the host targets empties the targets"), Tool->GetDebugParts().IsEmpty());
	TestTrue(TEXT("Clearing the host targets empties the settings"), Tool->GetDebugSettings().Parts.IsEmpty());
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
	Tool->SetDebugParts(MakeDefaultHostParts());
	TestEqual(TEXT("Tool retains its profile name"), Tool->ToolName, FName("ViewportProfile"));
	TestFalse(TEXT("Initialization is one-shot"), Tool->Initialize(Params));
	TestFalse(TEXT("Initially detached"), Tool->HasViewportController());
	Tool->SetViewportController(&FirstController);
	TestTrue(TEXT("Controller attaches"), Tool->HasViewportController());
	TestEqual(TEXT("Attach applies profile settings"), FirstController.NumProfileApplications, 1);
	TestEqual(TEXT("Attach applies initial debug settings"), FirstController.NumDebugApplications, 1);

	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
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
	Tool->SetDebugParts(MakeDefaultHostParts());
	Tool->SetViewportController(&Controller);
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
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
	Tool->SetDebugParts(MakeDefaultHostParts());
	Tool->SetViewportController(&Controller);
	TArray<FName> Events;
	Tool->OnChanged.AddLambda([&Events](FConstStructView)
	{
		Events.Add("Changed");
	});
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&Events, &NumCommits](FConstStructView)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportDebugHostPartsUndoTest, "CharacterEditTools.ViewportDebug.HostPartsUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportDebugHostPartsUndoTest::RunTest(const FString& Parameters)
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
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
	{
		++NumCommits;
	});

	const FName HairPartName(TEXT("Hair"));
	TArray<FCharacterViewportDebugPart> PartsWithHair = MakeDefaultHostParts();
	PartsWithHair.Add({ HairPartName, FText::GetEmpty() });
	const int32 NumApplicationsBeforeUpdate = Controller.NumDebugApplications;
	Tool->SetDebugParts(PartsWithHair);
	TestEqual(TEXT("Updating targets reapplies debug settings to the viewport"), Controller.NumDebugApplications, NumApplicationsBeforeUpdate + 1);
	TestTrue(TEXT("The viewport receives the added target"), Controller.LastDebugSettings.Parts.Contains(HairPartName));

	FCharacterViewportDebugPartSettings HairSettings;
	HairSettings.bShowBones = true;
	TestTrue(TEXT("Edit the added target"), Tool->SetDebugPartSettings(HairPartName, HairSettings));

	// The groom goes away without a transaction; undoing the edit restores settings that predate that change.
	Tool->SetDebugParts(MakeDefaultHostParts());
	TestFalse(TEXT("Removed target is gone"), Tool->GetDebugSettings().Parts.Contains(HairPartName));
	TestTrue(TEXT("Undo the removed target's edit"), GEditor->UndoTransaction());
	TestFalse(TEXT("Undo does not restore settings for removed targets"), Tool->GetDebugSettings().Parts.Contains(HairPartName));
	TestFalse(TEXT("Undo does not send removed targets to the viewport"), Controller.LastDebugSettings.Parts.Contains(HairPartName));
	TestEqual(TEXT("Undo keeps the current targets"), Tool->GetDebugParts().Num(), 2);

	// The face is edited, then the groom comes back; undoing the face edit restores settings without the groom.
	FCharacterViewportDebugPartSettings FaceSettings;
	FaceSettings.bShowLocalAxes = true;
	TestTrue(TEXT("Edit the face"), Tool->SetDebugPartSettings(FacePartName, FaceSettings));
	Tool->SetDebugParts(PartsWithHair);
	TestTrue(TEXT("Undo the face edit"), GEditor->UndoTransaction());
	TestFalse(TEXT("Undo restores the face settings"), GetDebugPartSettings(Tool->GetDebugSettings(), FacePartName).bShowLocalAxes);
	TestTrue(TEXT("Undo keeps a settings entry for targets added after the edit began"), Tool->GetDebugSettings().Parts.Contains(HairPartName));
	TestFalse(TEXT("Targets missing from the restored settings start from their defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), HairPartName).bShowBones);
	TestEqual(TEXT("Target updates never commit character state"), NumCommits, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportDebugReaddedPartUndoTest, "CharacterEditTools.ViewportDebug.ReaddedPartUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportDebugReaddedPartUndoTest::RunTest(const FString& Parameters)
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

	const FName HairPartName(TEXT("Hair"));
	TArray<FCharacterViewportDebugPart> PartsWithHair = MakeDefaultHostParts();
	PartsWithHair.Add({ HairPartName, FText::GetEmpty() });
	Tool->SetDebugParts(PartsWithHair);

	FCharacterViewportDebugPartSettings HairSettings;
	HairSettings.bShowBones = true;
	TestTrue(TEXT("Edit the first hair"), Tool->SetDebugPartSettings(HairPartName, HairSettings));

	// A second edit leaves an undo snapshot that still shows bones. Unlike a snapshot of the defaults, restoring it
	// onto the re-added target would be visible.
	HairSettings.BoneSize *= 2.0f;
	TestTrue(TEXT("Edit the first hair again"), Tool->SetDebugPartSettings(HairPartName, HairSettings));

	// A different groom takes over the name: the target was removed and added again with its defaults.
	Tool->SetDebugParts(MakeDefaultHostParts());
	Tool->SetDebugParts(PartsWithHair);
	TestFalse(TEXT("The re-added target starts from its defaults"), GetDebugPartSettings(Tool->GetDebugSettings(), HairPartName).bShowBones);

	TestTrue(TEXT("Undo the first hair's last edit"), GEditor->UndoTransaction());
	TestTrue(TEXT("Undo keeps a settings entry for the re-added target"), Tool->GetDebugSettings().Parts.Contains(HairPartName));
	TestFalse(TEXT("Undo does not resurrect settings of the previous incarnation"), GetDebugPartSettings(Tool->GetDebugSettings(), HairPartName).bShowBones);
	TestFalse(TEXT("Undo does not send stale settings to the viewport"), Controller.LastDebugSettings.Parts.FindChecked(HairPartName).bShowBones);

	// A target that stays in the host's list keeps its settings through undo and redo of its own edits.
	TestTrue(TEXT("Edit the current hair"), Tool->SetDebugPartSettings(HairPartName, HairSettings));
	TestTrue(TEXT("Undo the current hair's edit"), GEditor->UndoTransaction());
	TestFalse(TEXT("Undo restores the current incarnation's previous settings"), GetDebugPartSettings(Tool->GetDebugSettings(), HairPartName).bShowBones);
	TestTrue(TEXT("Redo the current hair's edit"), GEditor->RedoTransaction());
	TestTrue(TEXT("Redo restores the current incarnation's edit"), GetDebugPartSettings(Tool->GetDebugSettings(), HairPartName).bShowBones);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
