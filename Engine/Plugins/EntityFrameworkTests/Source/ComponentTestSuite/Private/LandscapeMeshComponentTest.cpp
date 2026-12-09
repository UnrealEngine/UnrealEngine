// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bounded.h"
#include "Component.h"
#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "MeshEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "SceneGraphUtil.h"
#include "LandscapeProxy.h"

#if WITH_AUTOMATION_WORKER && WITH_AUTOMATION_TESTS
#if WITH_EDITOR

#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Tests/AutomationEditorCommon.h"
#include "ActorEntitySubsystem.h"


#define LOCTEXT_NAMESPACE "LandscapeMeshComponentTest"
namespace LandscapeMeshComponentTest
{
	// Return an array of all components in the world of a given type (or derived from that type).
	template<typename T>
	static TArray<T*> GetAllComponentsFromWorld(UWorld* World)
	{
		TArray<T*> ComponentResults;
		for (TObjectIterator<verse::entity> It(/*AdditionalExclusionFlags =*/ RF_ClassDefaultObject, /*InInternalExclusionFlags =*/ EInternalObjectFlags::Garbage); It; ++It)
		{
			TNotNull<verse::entity*> Entity = *It;
			if (World == Entity->GetWorld())
			{
				T* Component = Entity->GetComponentByType<T>();
				if (Component)
				{
					ComponentResults.Add(Component);
				}
			}
		}
		return ComponentResults;
	}

	bool DoesWorldHaveLandscapeActorEntityInterop(UWorld* InWorld)
	{
		UActorEntitySubsystem* ActorEntitySubsystem = UActorEntitySubsystem::Get(InWorld);
		if (ActorEntitySubsystem == nullptr)
		{
			return false;
		}

		const FActorEntityInteropRules* LandscapeProxyInteropRules = ActorEntitySubsystem->FindInteropRulesForActor(GetDefault<ALandscapeProxy>());
		if (!LandscapeProxyInteropRules)
		{
			return false;
		}

		return LandscapeProxyInteropRules->ActorEntityConsidered != EConsideredForActorEntityInterop::No;
	}

	class FLandscapeMeshComponentTestGetBoundsLatent : public IAutomationLatentCommand
	{
		FAutomationTestBase* AutomationBase = nullptr;
	public:
		FLandscapeMeshComponentTestGetBoundsLatent(FAutomationTestBase* InAutomationBase)
			: AutomationBase(InAutomationBase)
		{
		}

		// Relay functions to pass errors back to the test instance
		bool TestNotNull(const TCHAR* What, const void* Value)
		{
			return AutomationBase->TestNotNull(What, Value);
		}

		bool TestEqual(const TCHAR* What, int32 Actual, int32 Expected)
		{
			return AutomationBase->TestEqual(What, Actual, Expected);
		}

		bool TestTrue(const TCHAR* What, bool Value)
		{
			return AutomationBase->TestTrue(What, Value);
		}

		void DoTest()
		{
			ENTITY_TEST_NOT_NULL("Can't find editor", GEditor);
			const FWorldContext* PIEWorldContext = GEditor->GetPIEWorldContext();
			UWorld* PIEWorld = PIEWorldContext ? PIEWorldContext->World() : nullptr;
			ENTITY_TEST_NOT_NULL("Failed to start PIE", PIEWorld);

			const bool bHasLandscapeActorEntityInterop = DoesWorldHaveLandscapeActorEntityInterop(PIEWorld);
			if (!bHasLandscapeActorEntityInterop)
			{
				AutomationBase->AddInfo(TEXT("Skipping LandscapeMeshComponent test: world does not have landscape Actor/Entity interop enabled."));
				return;
			}

			int32 LandscapeMeshes = 0;
			int32 InvalidBoxes = 0;

			TArray<verse::mesh_component*> MeshComponents = GetAllComponentsFromWorld<verse::mesh_component>(PIEWorld);
			for (verse::mesh_component* Component : MeshComponents)
			{
				// No official way to identify landscape mesh_components, so just check the pathname.
				// Note that the map also contains a sky mesh_component.
				FString PathName = Component->GetPathName();
				if (PathName.Find("LandscapeHeightfieldCollisionComponent") != INDEX_NONE)
				{
					LandscapeMeshes += 1;

					FBoundedBox LocalBox;
					FBoundedBox GlobalBox;
					Component->GetBoundedLocalBox(LocalBox);
					Component->GetBoundedGlobalBox(GlobalBox);

					auto LandscapeBoxIsValid = [](const FBoundedBox& BoundedBox) -> bool
						{
							FBox Box = FBoundedBox::ToFBox(BoundedBox);
							return Box.IsValid && Box.GetVolume() > 1.0;
						};

					if (!LandscapeBoxIsValid(LocalBox) || !LandscapeBoxIsValid(GlobalBox))
					{
						InvalidBoxes += 1;
					}
				}
			}

			// Did we find the expected 4 landscape mesh_components?  If this fails, this suggests that the FLandscapeComponentBridge in the ActorEntity interop system didn't work.
			ENTITY_TEST_EQUAL("Failed to find 4 landscape mesh_components", LandscapeMeshes, 4);

			// If the landscape mesh_components were found, but had invalid bounding boxes, this suggests the UMeshEntityComponentImpl_Landscape is failing to initialize.
			ENTITY_TEST_EQUAL("Landscape mesh_components had invalid bounding boxes", InvalidBoxes, 0);
		}

		virtual bool Update() override
		{
			DoTest();  // ENTITY_TEST macros require a function that returns void
			return true;
		}
	};

	DEFINE_LATENT_AUTOMATION_COMMAND_ONE_PARAMETER(FLandscapeMeshComponentTestGetBoundsCleanup, bool, bDisableActorEntityCVar);
	bool FLandscapeMeshComponentTestGetBoundsCleanup::Update()
	{
		if (bDisableActorEntityCVar)
		{
			// Restore the old (off) value of the cvar, if requested
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ActorEntity.Enabled")))
			{
				CVar->Set(false);
			}
		}

		FAutomationEditorCommonUtils::CreateNewMap();  //close the landscape test map
		return true;
	}

	// This test:
	// 1) Loads a map containing a landscape with the ActorEntity interop system enabled.
	// 2) Tests that landscape entities and mesh_components were created and added to the world.
	// 3) Tests that those mesh_components provide valid bounding boxes.
	// This verifies that ActorEntity interop is functioning for landscape and their UMeshEntityComponentImpl are being initialized successfully.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeMeshComponentTestGetBounds, "SceneGraph.Entity.Component.LandscapeMeshComponent.GetBounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FLandscapeMeshComponentTestGetBounds::RunTest(const FString& Parameters)
	{
		// Temporarily enable the ActorEntity interop system, if needed
		bool bNeedCVarCleanup = false;
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ActorEntity.Enabled")))
		{
			if (!CVar->GetBool())
			{ 
				CVar->Set(true);
				bNeedCVarCleanup = true;
			}
		}

		const FString MapFilename = TEXT("/EntityFramework/LandscapeTest/LandscapeMeshComponentTest");
		ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(MapFilename));
		ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(true));							// ActorEntity interop is only active when simulating
		ADD_LATENT_AUTOMATION_COMMAND(FWaitForSpecifiedMapToLoadCommand(MapFilename));
		ADD_LATENT_AUTOMATION_COMMAND(FLandscapeMeshComponentTestGetBoundsLatent(this));// The actual test
		ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand);
		ADD_LATENT_AUTOMATION_COMMAND(FCloseAllAssetEditorsCommand);
		ADD_LATENT_AUTOMATION_COMMAND(FLandscapeMeshComponentTestGetBoundsCleanup(bNeedCVarCleanup));
		return true;
	};

} // LandscapeMeshComponentTest

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
#endif // WITH_AUTOMATION_WORKER && WITH_AUTOMATION_TESTS

