// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "Animation/Skeleton.h"
#include "AnimNextTest.h"
#include "AssetToolsModule.h"
#include "BlendProfileStandalone.h"
#include "CQTest.h"
#include "Factories/Factory.h"
#include "IAssetTools.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "SkeletonHierarchyTableType.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

// Creates blend profiles the way Python does: through IAssetTools::CreateAsset, without the factory's ConfigureProperties dialogs.
TEST_CLASS(FBlendProfileStandaloneFactoryTests, "Animation.HierarchyTable.BlendProfileStandalone.Factory")
{
	UObject* Asset = nullptr;

	AFTER_EACH()
	{
		// Deleting doesn't collect garbage, and an asset still in memory blocks creating one with its name on the next run.
		UE::UAF::Tests::FUtils::CleanupAfterTests();
		if (Asset)
		{
			ObjectTools::DeleteSingleObject(Asset);
			Asset = nullptr;
		}
		UE::UAF::Tests::FUtils::CleanupAfterTests();
	}

	// The factory lives in a private editor module, so reach it through reflection, as scripts do.
	static UFactory* NewFactory()
	{
		UClass* FactoryClass = FindObject<UClass>(nullptr, TEXT("/Script/HierarchyTableAnimationEditor.BlendProfileStandaloneFactory"));
		return FactoryClass ? NewObject<UFactory>(GetTransientPackage(), FactoryClass) : nullptr;
	}

	static UObject* CreateAsset(const TCHAR* InAssetName, UFactory* InFactory)
	{
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		return AssetTools.CreateAsset(InAssetName, TEXT("/Game/BlendProfileStandaloneFactoryTests"), UBlendProfileStandalone::StaticClass(), InFactory);
	}

	TEST_METHOD(CreateAsset_WithoutSkeleton_ReturnsNull)
	{
		UFactory* Factory = NewFactory();
		ASSERT_THAT(IsNotNull(Factory));

		TestRunner->AddExpectedMessagePlain(TEXT("the factory has no skeleton"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);
		Asset = CreateAsset(TEXT("BP_NoSkeleton"), Factory);
		ASSERT_THAT(IsNull(Asset));
	}

	TEST_METHOD(CreateAsset_WithSkeleton_BuildsHierarchy)
	{
		USkeleton* Skeleton = LoadObject<USkeleton>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube_Skeleton.SkeletalCube_Skeleton"));
		ASSERT_THAT(IsNotNull(Skeleton));

		UFactory* Factory = NewFactory();
		ASSERT_THAT(IsNotNull(Factory));

		FObjectPropertyBase* SkeletonProperty = FindFProperty<FObjectPropertyBase>(Factory->GetClass(), TEXT("Skeleton"));
		ASSERT_THAT(IsNotNull(SkeletonProperty));
		SkeletonProperty->SetObjectPropertyValue_InContainer(Factory, Skeleton);

		Asset = CreateAsset(TEXT("BP_WithSkeleton"), Factory);
		UBlendProfileStandalone* BlendProfile = Cast<UBlendProfileStandalone>(Asset);
		ASSERT_THAT(IsNotNull(BlendProfile));
		ASSERT_THAT(IsNotNull(BlendProfile->Table.Get()));
		ASSERT_THAT(AreEqual(Skeleton, BlendProfile->Table->GetTableMetadata<FHierarchyTable_TableType_Skeleton>().Skeleton.Get()));
		// The skeletal cube has two bones.
		ASSERT_THAT(AreEqual(2, BlendProfile->Table->GetTableData().Num()));
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
