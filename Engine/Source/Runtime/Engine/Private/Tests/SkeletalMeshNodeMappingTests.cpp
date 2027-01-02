// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/NodeMappingContainer.h"
#include "Engine/Blueprint.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/AutomationTest.h"
#include "SkeletalMeshEngineData.h"
#include "UObject/Package.h"

/** A control rig asks the mesh for the node mapping that was made for its own Blueprint. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshNodeMappingLookupTest, "System.Engine.SkeletalMesh.NodeMappingLookup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkeletalMeshNodeMappingLookupTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	auto MakeBlueprint = []()
	{
		UBlueprint* Blueprint = NewObject<UBlueprint>(GetTransientPackage(), NAME_None, RF_Transient);
		Blueprint->GeneratedClass = UObject::StaticClass(); // the container looks for nodes in its default object
		return Blueprint;
	};
	auto MakeContainer = [Mesh](UBlueprint* Source)
	{
		UNodeMappingContainer* Container = NewObject<UNodeMappingContainer>(Mesh);
		Container->SetSourceAsset(Source);
		return Container;
	};

	UBlueprint* FirstSource = MakeBlueprint();
	UBlueprint* SecondSource = MakeBlueprint();
	UNodeMappingContainer* First = MakeContainer(FirstSource);
	UNodeMappingContainer* Second = MakeContainer(SecondSource);
	FSkeletalMeshEngineData& Data = Mesh->GetPartial<FSkeletalMeshEngineData>();
	Data.SetNodeMappingData({ nullptr, First, Second });

	// Catches: a rig that moves the wrong bones, because it gets the mapping of another rig
	TestTrue(TEXT("The first source has the first mapping"), Data.GetNodeMappingContainer(FirstSource) == First);
	TestTrue(TEXT("The second source has the second mapping"), Data.GetNodeMappingContainer(SecondSource) == Second);
	TestNull(TEXT("Another source has no mapping"), Data.GetNodeMappingContainer(MakeBlueprint()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
