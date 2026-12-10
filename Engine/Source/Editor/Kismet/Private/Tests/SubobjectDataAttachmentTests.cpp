// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/SceneComponent.h"
#include "CoreTypes.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "SubobjectData.h"
#include "SubobjectDataHandle.h"
#include "SubobjectDataSubsystem.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace SubobjectDataAttachmentTestUtils
{
	// An actor Blueprint with a parent and a child scene component in its construction script.
	// CreateBlueprint makes the Blueprint standalone, so release that for GC on scope exit.
	struct FTempBlueprint
	{
		UBlueprint* Blueprint = nullptr;
		USCS_Node* ParentNode = nullptr;
		USCS_Node* ChildNode = nullptr;
		TArray<FSubobjectDataHandle> Handles;

		explicit FTempBlueprint(const TCHAR* Prefix)
			: Blueprint(FKismetEditorUtilities::CreateBlueprint(
				AActor::StaticClass(),
				GetTransientPackage(),
				MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), FName(Prefix)),
				BPTYPE_Normal,
				UBlueprint::StaticClass(),
				UBlueprintGeneratedClass::StaticClass(),
				NAME_None))
		{
			USimpleConstructionScript* ConstructionScript = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
			USubobjectDataSubsystem* Subsystem = USubobjectDataSubsystem::Get();
			if (ConstructionScript && Subsystem && Blueprint->GeneratedClass)
			{
				ParentNode = ConstructionScript->CreateNode(USceneComponent::StaticClass(), "AttachParent");
				ConstructionScript->AddNode(ParentNode);
				ChildNode = ConstructionScript->CreateNode(USceneComponent::StaticClass(), "AttachChild");
				ParentNode->AddChildNode(ChildNode);

				// The gather takes an actor context, which for a Blueprint is its class default object
				Subsystem->GatherSubobjectData(Blueprint->GeneratedClass->GetDefaultObject(), Handles);
			}
		}

		~FTempBlueprint()
		{
			if (Blueprint)
			{
				Blueprint->ClearFlags(RF_Standalone);
			}
		}

		FSubobjectData* FindData(const USCS_Node* Node) const
		{
			for (const FSubobjectDataHandle& Handle : Handles)
			{
				FSubobjectData* Data = Handle.GetData();
				if (Data && Node && Data->GetComponentTemplate() == Node->ComponentTemplate)
				{
					return Data;
				}
			}
			return nullptr;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubobjectDataSetupAttachmentSocket, "Blueprints.SubobjectData.SetupAttachment.AppliesSocketName", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSubobjectDataSetupAttachmentSocket::RunTest(const FString& Parameters)
{
	SubobjectDataAttachmentTestUtils::FTempBlueprint TempBlueprint(TEXT("SubobjectDataSetupAttachmentSocketBP"));
	FSubobjectData* ParentData = TempBlueprint.FindData(TempBlueprint.ParentNode);
	FSubobjectData* ChildData = TempBlueprint.FindData(TempBlueprint.ChildNode);
	if (!TestNotNull(TEXT("Parent subobject data"), ParentData) || !TestNotNull(TEXT("Child subobject data"), ChildData))
	{
		return false;
	}

	const FName SocketName("TestSocket");
	const USceneComponent* ParentTemplate = Cast<USceneComponent>(ParentData->GetComponentTemplate());
	const USceneComponent* ChildTemplate = Cast<USceneComponent>(ChildData->GetComponentTemplate());

	ChildData->SetupAttachment(SocketName, ParentData->GetHandle());

	TestEqual(TEXT("Template attach socket"), ChildTemplate->GetAttachSocketName(), SocketName);
	TestTrue(TEXT("Template attach parent"), ChildTemplate->GetAttachParent() == ParentTemplate);
	TestEqual(TEXT("Construction script node socket"), TempBlueprint.ChildNode->AttachToName, SocketName);
	TestEqual(TEXT("Subobject data socket"), ChildData->GetSocketFName(), SocketName);
	return true;
}

// The details panel clears a socket through this path, and gives no parent handle
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSubobjectDataSetupAttachmentClear, "Blueprints.SubobjectData.SetupAttachment.NoneClearsSocketAndKeepsParent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSubobjectDataSetupAttachmentClear::RunTest(const FString& Parameters)
{
	SubobjectDataAttachmentTestUtils::FTempBlueprint TempBlueprint(TEXT("SubobjectDataSetupAttachmentClearBP"));
	FSubobjectData* ParentData = TempBlueprint.FindData(TempBlueprint.ParentNode);
	FSubobjectData* ChildData = TempBlueprint.FindData(TempBlueprint.ChildNode);
	if (!TestNotNull(TEXT("Parent subobject data"), ParentData) || !TestNotNull(TEXT("Child subobject data"), ChildData))
	{
		return false;
	}

	const USceneComponent* ParentTemplate = Cast<USceneComponent>(ParentData->GetComponentTemplate());
	const USceneComponent* ChildTemplate = Cast<USceneComponent>(ChildData->GetComponentTemplate());

	const FName SocketName("TestSocket");
	ChildData->SetupAttachment(SocketName, ParentData->GetHandle());
	TestEqual(TEXT("Template attach socket before clear"), ChildTemplate->GetAttachSocketName(), SocketName);
	TestEqual(TEXT("Construction script node socket before clear"), TempBlueprint.ChildNode->AttachToName, SocketName);

	ChildData->SetupAttachment(NAME_None);

	TestEqual(TEXT("Template attach socket"), ChildTemplate->GetAttachSocketName(), FName(NAME_None));
	TestTrue(TEXT("Template attach parent"), ChildTemplate->GetAttachParent() == ParentTemplate);
	TestEqual(TEXT("Construction script node socket"), TempBlueprint.ChildNode->AttachToName, FName(NAME_None));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
