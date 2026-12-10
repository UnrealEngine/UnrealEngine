// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests for UMeshComponent::RuntimeOverrideMaterialObjects: a non-null entry replaces OverrideMaterials for its slot in
// FStaticMeshComponentHelper::GetOverrideMaterial, FStaticMeshSceneProxyDesc and GetMaterialStreamingData; SetMaterial and
// EmptyOverrideMaterials clear it.

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureStreamingTypes.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "StaticMeshComponentHelper.h"
#include "StaticMeshSceneProxyDesc.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace MeshRuntimeOverrideMaterialTests
{
	/** UMaterial stands in for a runtime material: IMaterial::FromObject resolves a UMaterialInterface to itself. */
	UMaterial* NewTestMaterial()
	{
		return NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	}

	IMaterial* AsIMaterial(UMaterialInterface* Material)
	{
		return Material;
	}

	UStaticMeshComponent* NewTestComponent()
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		// Any engine mesh with a material slot and UV channel data; texture streaming needs both.
		Component->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
		return Component;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshRuntimeOverrideMaterialResolutionTest, "System.Engine.Components.MeshComponent.RuntimeOverrideMaterial.ReplacesOverrideMaterialsForItsSlot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshRuntimeOverrideMaterialResolutionTest::RunTest(const FString& Parameters)
{
	using namespace MeshRuntimeOverrideMaterialTests;

	UStaticMeshComponent* Component = NewTestComponent();
	UMaterial* SlotMaterial = NewTestMaterial();
	UMaterial* RuntimeMaterial = NewTestMaterial();

	Component->SetMaterial(0, SlotMaterial);
	TestTrue(TEXT("Without a runtime override the slot resolves to OverrideMaterials"), FStaticMeshComponentHelper::GetOverrideMaterial(*Component, 0) == AsIMaterial(SlotMaterial));

	Component->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	TestTrue(TEXT("GetRuntimeOverrideMaterial returns the override"), Component->GetRuntimeOverrideMaterial(0) == AsIMaterial(RuntimeMaterial));
	TestTrue(TEXT("FStaticMeshComponentHelper::GetOverrideMaterial returns the runtime override"), FStaticMeshComponentHelper::GetOverrideMaterial(*Component, 0) == AsIMaterial(RuntimeMaterial));
	TestTrue(TEXT("OverrideMaterials keeps the assigned material"), Component->OverrideMaterials.IsValidIndex(0) && Component->OverrideMaterials[0] == SlotMaterial);

	const FStaticMeshSceneProxyDesc Desc(Component);
	TestTrue(TEXT("The scene proxy desc renders the runtime override for the slot"), Desc.OverrideMaterials.IsValidIndex(0) && Desc.OverrideMaterials[0] == AsIMaterial(RuntimeMaterial));

	// A runtime override on a slot past OverrideMaterials grows the desc's array.
	Component->SetRuntimeOverrideMaterial(3, RuntimeMaterial);
	const FStaticMeshSceneProxyDesc GrownDesc(Component);
	TestTrue(TEXT("The desc covers a runtime override on a slot without an OverrideMaterials entry"), GrownDesc.OverrideMaterials.IsValidIndex(3) && GrownDesc.OverrideMaterials[3] == AsIMaterial(RuntimeMaterial));
	TestTrue(TEXT("Slots in between have no override"), GrownDesc.OverrideMaterials.IsValidIndex(2) && GrownDesc.OverrideMaterials[2] == nullptr);

	Component->SetRuntimeOverrideMaterial(0, nullptr);
	TestTrue(TEXT("Clearing the runtime override restores OverrideMaterials"), FStaticMeshComponentHelper::GetOverrideMaterial(*Component, 0) == AsIMaterial(SlotMaterial));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshRuntimeOverrideMaterialSetMaterialTest, "System.Engine.Components.MeshComponent.RuntimeOverrideMaterial.SetMaterialAndEmptyOverrideMaterialsClearIt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshRuntimeOverrideMaterialSetMaterialTest::RunTest(const FString& Parameters)
{
	using namespace MeshRuntimeOverrideMaterialTests;

	UStaticMeshComponent* Component = NewTestComponent();
	UMaterial* SlotMaterial = NewTestMaterial();
	UMaterial* OtherMaterial = NewTestMaterial();
	UMaterial* RuntimeMaterial = NewTestMaterial();

	Component->SetMaterial(0, SlotMaterial);
	Component->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	Component->SetMaterial(0, SlotMaterial);
	TestNull(TEXT("SetMaterial with the material already in OverrideMaterials still clears the runtime override"), Component->GetRuntimeOverrideMaterial(0));
	TestTrue(TEXT("The slot renders the assigned material again"), FStaticMeshComponentHelper::GetOverrideMaterial(*Component, 0) == AsIMaterial(SlotMaterial));

	Component->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	Component->SetMaterial(0, OtherMaterial);
	TestNull(TEXT("SetMaterial with a new material clears the runtime override"), Component->GetRuntimeOverrideMaterial(0));
	TestTrue(TEXT("The slot renders the newly assigned material"), FStaticMeshComponentHelper::GetOverrideMaterial(*Component, 0) == AsIMaterial(OtherMaterial));

	Component->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	Component->SetRuntimeOverrideMaterial(1, RuntimeMaterial);
	Component->SetMaterial(1, SlotMaterial);
	TestNull(TEXT("SetMaterial clears its own slot's runtime override"), Component->GetRuntimeOverrideMaterial(1));
	TestTrue(TEXT("SetMaterial clears only its own slot's runtime override"), Component->GetRuntimeOverrideMaterial(0) == AsIMaterial(RuntimeMaterial));

	Component->SetRuntimeOverrideMaterial(2, RuntimeMaterial);
	Component->EmptyOverrideMaterials();
	TestNull(TEXT("EmptyOverrideMaterials clears every runtime override"), Component->GetRuntimeOverrideMaterial(0));
	TestNull(TEXT("EmptyOverrideMaterials clears runtime overrides past the first slot"), Component->GetRuntimeOverrideMaterial(2));
	TestNull(TEXT("FStaticMeshComponentHelper::GetOverrideMaterial reports no override"), FStaticMeshComponentHelper::GetOverrideMaterial(*Component, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshRuntimeOverrideMaterialStreamingTest, "System.Engine.Components.MeshComponent.RuntimeOverrideMaterial.TextureStreamingUsesIt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshRuntimeOverrideMaterialStreamingTest::RunTest(const FString& Parameters)
{
	using namespace MeshRuntimeOverrideMaterialTests;

	UStaticMeshComponent* Component = NewTestComponent();
	UMaterial* SlotMaterial = NewTestMaterial();
	UMaterial* RuntimeMaterial = NewTestMaterial();
	Component->SetMaterial(0, SlotMaterial);

	FPrimitiveMaterialInfo WithoutOverride;
	TestTrue(TEXT("The slot has streaming data"), Component->GetMaterialStreamingData(0, WithoutOverride));
	TestTrue(TEXT("Without a runtime override, streaming reads GetMaterial"), WithoutOverride.Material == AsIMaterial(SlotMaterial));

	// The runtime override's own IMaterial texture queries include textures set as its parameters, so streaming must
	// read the override, not the slot's UMaterialInterface.
	Component->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	FPrimitiveMaterialInfo WithOverride;
	TestTrue(TEXT("The slot has streaming data with a runtime override"), Component->GetMaterialStreamingData(0, WithOverride));
	TestTrue(TEXT("Streaming reads the runtime override"), WithOverride.Material == AsIMaterial(RuntimeMaterial));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshRuntimeOverrideMaterialCapabilityTest, "System.Engine.Components.MeshComponent.RuntimeOverrideMaterial.OnlyComponentsThatRenderItStoreIt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshRuntimeOverrideMaterialCapabilityTest::RunTest(const FString& Parameters)
{
	using namespace MeshRuntimeOverrideMaterialTests;

	UStaticMeshComponent* StaticMeshComponent = NewTestComponent();
	TestTrue(TEXT("Static mesh components render runtime overrides"), StaticMeshComponent->RendersRuntimeOverrideMaterials());

	USkeletalMeshComponent* SkeletalMeshComponent = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	TestFalse(TEXT("Skeletal mesh components do not render runtime overrides"), SkeletalMeshComponent->RendersRuntimeOverrideMaterials());
	SkeletalMeshComponent->SetRuntimeOverrideMaterial(0, nullptr);
	TestNull(TEXT("Clearing a slot works on any mesh component"), SkeletalMeshComponent->GetRuntimeOverrideMaterial(0));

	// Setting the slot's current runtime override again does nothing, as with SetMaterial.
	UMaterial* RuntimeMaterial = NewTestMaterial();
	StaticMeshComponent->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	StaticMeshComponent->SetRuntimeOverrideMaterial(0, RuntimeMaterial);
	TestTrue(TEXT("Setting the same runtime override again keeps it"), StaticMeshComponent->GetRuntimeOverrideMaterial(0) == AsIMaterial(RuntimeMaterial));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
