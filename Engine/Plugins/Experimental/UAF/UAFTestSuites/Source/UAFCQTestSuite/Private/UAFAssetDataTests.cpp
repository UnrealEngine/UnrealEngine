// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAssetDataTests.h"

#include "Injection/InjectionSiteTrait.h"
#include "Traits/BlendSpacePlayerTraitData.h"

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CoreMinimal.h"
#include "UAFTestsUtilities.h"
#include "CQTest.h"
#include "Asset/UAFAnimGraphAssetData.h"
#include "Factory/AnimGraphFactory.h"
#include "Traits/SequencePlayerTraitData.h"
#include "UAF/UAFAssetData.h"
#include "UAF/UAFAssetFactory.h"

TEST_CLASS(FUAFAssetDataTests, "Animation.UAF.Functional")
{
	TObjectPtr<UUAFAssetDataTestObject> TestObject;
	FTopLevelAssetPath UAFAssetDataTestObjectClassPath;
	TEST_METHOD(Verify_Asset_Factory)
	{
		TestCommandBuilder
		.Do(TEXT("Register Test Asset Data"), [&]()
			{
				ASSERT_THAT(IsFalse(UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses().Contains(UUAFAssetDataTestObject::StaticClass())))
				ASSERT_THAT(IsFalse(UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses<FUAFGraphFactoryAsset_Test>().Contains(UUAFAssetDataTestObject::StaticClass())))
				ASSERT_THAT(IsFalse(UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses<FUAFGraphFactoryAsset>().Contains(UUAFAssetDataTestObject::StaticClass())))
				
				UAFAssetDataTestObjectClassPath = UE::UAF::FAssetDataFactory::RegisterAsset<FUAFGraphFactoryAsset_Test, UUAFAssetDataTestObject>(
		[](const UUAFAssetDataTestObject* TestObject)
				{
						FUAFGraphFactoryAsset_Test TestAsset;
						TestAsset.TestData = TestObject->TestData;
						return TestAsset;
				});

				ASSERT_THAT(IsTrue(UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses().Contains(UUAFAssetDataTestObject::StaticClass())))
				ASSERT_THAT(IsTrue(UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses<FUAFGraphFactoryAsset_Test>().Contains(UUAFAssetDataTestObject::StaticClass())))
				ASSERT_THAT(IsTrue(UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses<FUAFGraphFactoryAsset>().Contains(UUAFAssetDataTestObject::StaticClass())))
			})
		.Then( TEXT("Create Asset Data From Factory"), [&]()
			{
				int TestNumber = 1234;
				TestObject = NewObject<UUAFAssetDataTestObject>();
				TestObject->TestData = TestNumber;

				// Try to create a test asset from the object
				UE::UAF::FAssetHandle TestInstanceStruct = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject(TestObject);

				ASSERT_THAT(IsTrue(TestInstanceStruct.IsValid()));
				ASSERT_THAT(IsNotNull(TestInstanceStruct.GetPtr<FUAFGraphFactoryAsset_Test>()));
				ASSERT_THAT(AreEqual(TestNumber, TestInstanceStruct.Get<FUAFGraphFactoryAsset_Test>().TestData));

				// Verify that the templated version works for the same type
				TInstancedStruct<FUAFGraphFactoryAsset_Test> TestInstanceStruct2 = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset_Test>(TestObject);
				ASSERT_THAT(IsTrue(TestInstanceStruct2.IsValid()));
				ASSERT_THAT(AreEqual(TestNumber, TestInstanceStruct2.Get().TestData));

				// Verify that the templated version works for base type
				TInstancedStruct<FUAFGraphFactoryAsset> GraphFactoryAsset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(TestObject);
				ASSERT_THAT(IsTrue(GraphFactoryAsset.IsValid()));
				ASSERT_THAT(AreEqual(TestNumber, GraphFactoryAsset.Get<FUAFGraphFactoryAsset_Test>().TestData));

				// Verify that if we ask for an incompatible derived data type, it wont produce a asset data
				TInstancedStruct<FUAFGraphFactoryAsset_Animation> TestInstanceStruct3 = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset_Animation>(TestObject);
				ASSERT_THAT(IsFalse(TestInstanceStruct3.IsValid()));
			})
		.OnTearDown(TEXT("Unregister Test Asset Data"), [&]()
		{
			UE::UAF::FAssetDataFactory::UnregisterAsset(UAFAssetDataTestObjectClassPath);
			TestObject = nullptr;
		});
	}
	
	TObjectPtr<UAnimSequence> Sequence;
	TInstancedStruct<FUAFGraphFactoryAsset_Animation> AnimAsset;
	float TestRateScale = 1.5f;
	UE::UAF::EAnimAssetLoopMode TestLoopMode = UE::UAF::EAnimAssetLoopMode::ForceLoop;
	TEST_METHOD(Verify_Core_Asset_Types_Anim_Sequence)
	{
	
		TestCommandBuilder.Do(TEXT("Setup"), [&]()
			{
				Sequence = NewObject<UAnimSequence>();
				ASSERT_THAT(IsNotNull(Sequence));
			})
		.Then(TEXT("Generate Asset Data"), [&]()
			{
				AnimAsset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset_Animation>(Sequence);
				ASSERT_THAT(IsTrue(AnimAsset.IsValid()));
				ASSERT_THAT(AreEqual(Sequence, AnimAsset.Get().AnimationSequence));
				AnimAsset.GetMutable().PlayRate = TestRateScale;
				AnimAsset.GetMutable().LoopMode = TestLoopMode;
			})
		.Then(TEXT("Generate Factory Params From Asset"), [&]()
			{
				FAnimNextFactoryParams Params = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(AnimAsset);
				FAnimNextSimpleAnimGraphBuilder& GraphBuilder = ((FAnimNextSimpleAnimGraphBuilder&)Params.GetBuilder());
				ASSERT_THAT(IsTrue(GraphBuilder.Stacks.Num() > 0));
				ASSERT_THAT(IsTrue(GraphBuilder.Stacks[0].TraitDescs.Num() > 0));
				const FAnimNextSimpleAnimGraphBuilderTraitDesc* SequencePlayerTraitDesc = GraphBuilder.Stacks[0].TraitDescs.FindByPredicate(
					[](const FAnimNextSimpleAnimGraphBuilderTraitDesc& Item)
					{
						return Item.TraitData.GetPtr<UE::UAF::FSequencePlayerData>() != nullptr;
					});
				ASSERT_THAT(IsNotNull(SequencePlayerTraitDesc));
				ASSERT_THAT(IsNotNull(SequencePlayerTraitDesc->TraitData.GetMemory()));
				
				const UE::UAF::FSequencePlayerData* TypedSequencePlayerData = SequencePlayerTraitDesc->TraitData.GetPtr<UE::UAF::FSequencePlayerData>();
				ASSERT_THAT(IsNotNull(TypedSequencePlayerData));
				ASSERT_THAT(IsNear(TestRateScale, TypedSequencePlayerData->PlayRate, UE_SMALL_NUMBER));
				ASSERT_THAT(AreEqual(TestLoopMode, TypedSequencePlayerData->LoopMode));
				
			})
		.OnTearDown(TEXT("Tear Down"), [&]()
		{
			AnimAsset.Reset();
			Sequence = nullptr;
		});
	}

	TObjectPtr<UBlendSpace> BlendSpace;
	TInstancedStruct<FUAFGraphFactoryAsset_BlendSpace> BlendSpace_Asset;
	float TestX = 1.3f;
	float TestY = 2.3f;
	TEST_METHOD(Verify_Core_Asset_Types_BlendSpace)
	{
		TestCommandBuilder.Do(TEXT("Setup"), [&]()
			{
				BlendSpace = NewObject<UBlendSpace>();
				ASSERT_THAT(IsNotNull(BlendSpace));
			})
		.Then(TEXT("Generate Asset Data"), [&]()
			{
				BlendSpace_Asset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset_BlendSpace>(BlendSpace);
				ASSERT_THAT(IsTrue(BlendSpace_Asset.IsValid()));
				ASSERT_THAT(AreEqual(BlendSpace, BlendSpace_Asset.Get().BlendSpace));
				BlendSpace_Asset.GetMutable().PlayRate = TestRateScale;
				BlendSpace_Asset.GetMutable().XAxisSamplePoint = TestX;
				BlendSpace_Asset.GetMutable().YAxisSamplePoint = TestY;
			})
		.Then(TEXT("Generate Factory Params From Asset"), [&]()
			{
				FAnimNextFactoryParams Params = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(BlendSpace_Asset);
				FAnimNextSimpleAnimGraphBuilder& GraphBuilder = ((FAnimNextSimpleAnimGraphBuilder&)Params.GetBuilder());
				ASSERT_THAT(IsTrue(GraphBuilder.Stacks.Num() > 0));
				ASSERT_THAT(IsTrue(GraphBuilder.Stacks[0].TraitDescs.Num() > 0));
				const FAnimNextSimpleAnimGraphBuilderTraitDesc* BlendSpacePlayerTraitDesc = GraphBuilder.Stacks[0].TraitDescs.FindByPredicate(
					[](const FAnimNextSimpleAnimGraphBuilderTraitDesc& Item)
					{
						return Item.TraitData.GetPtr<UE::UAF::FBlendSpacePlayerData>() != nullptr;
					});
				ASSERT_THAT(IsNotNull(BlendSpacePlayerTraitDesc));
				ASSERT_THAT(IsNotNull(BlendSpacePlayerTraitDesc->TraitData.GetMemory()));

				const UE::UAF::FBlendSpacePlayerData* TypedBlendSpacePlayerData = BlendSpacePlayerTraitDesc->TraitData.GetPtr<UE::UAF::FBlendSpacePlayerData>();
				ASSERT_THAT(IsNotNull(TypedBlendSpacePlayerData));
				ASSERT_THAT(IsNear(TestRateScale, TypedBlendSpacePlayerData->PlayRate, UE_SMALL_NUMBER));
				ASSERT_THAT(IsNear(TestX, TypedBlendSpacePlayerData->XAxisSamplePoint, UE_SMALL_NUMBER));
				ASSERT_THAT(IsNear(TestY, TypedBlendSpacePlayerData->YAxisSamplePoint, UE_SMALL_NUMBER));
			})
		.OnTearDown(TEXT("Tear Down"), [&]()
		{
			BlendSpace_Asset.Reset();
			BlendSpace = nullptr;
		});
	}
	
	TObjectPtr<UUAFAnimGraph> Graph;
    TInstancedStruct<FUAFGraphFactoryAsset_Graph> Graph_Asset;
    TEST_METHOD(Verify_Core_Asset_Types_Graph)
    {
    	TestCommandBuilder.Do(TEXT("Setup"), [&]()
    		{
    			Graph = NewObject<UUAFAnimGraph>();
    			ASSERT_THAT(IsNotNull(Graph));
    		})
    	.Then(TEXT("Generate Asset Data"), [&]()
    		{
    			Graph_Asset = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset_Graph>(Graph);
    			ASSERT_THAT(IsTrue(Graph_Asset.IsValid()));
    			ASSERT_THAT(AreEqual(Graph, Graph_Asset.Get().AnimationGraph));
    		})
    	.Then(TEXT("Generate Factory Params From Asset"), [&]()
    		{
    			FAnimNextFactoryParams Params = UE::UAF::FAnimGraphFactory::GetDefaultParamsForAsset(Graph_Asset);
    			FAnimNextSimpleAnimGraphBuilder& GraphBuilder = ((FAnimNextSimpleAnimGraphBuilder&)Params.GetBuilder());
    			ASSERT_THAT(IsTrue(GraphBuilder.Stacks.Num() > 0));
    			ASSERT_THAT(IsTrue(GraphBuilder.Stacks[0].TraitDescs.Num() > 0));
    			const FAnimNextSimpleAnimGraphBuilderTraitDesc* InjectionSiteTraitDesc = GraphBuilder.Stacks[0].TraitDescs.FindByPredicate(
    				[](const FAnimNextSimpleAnimGraphBuilderTraitDesc& Item)
    				{
    					return Item.TraitData.GetPtr<UE::UAF::FInjectionSiteTraitData>() != nullptr;
    				});
    			ASSERT_THAT(IsNotNull(InjectionSiteTraitDesc));
    			ASSERT_THAT(IsNotNull(InjectionSiteTraitDesc->TraitData.GetMemory()));

    			const UE::UAF::FInjectionSiteTraitData* InjectionSiteData = InjectionSiteTraitDesc->TraitData.GetPtr<UE::UAF::FInjectionSiteTraitData>();
    			ASSERT_THAT(IsNotNull(InjectionSiteData));
    			ASSERT_THAT(AreEqual(InjectionSiteData->Graph.Asset, Graph));
    		})
    	.OnTearDown(TEXT("Tear Down"), [&]()
    	{
    		Graph_Asset.Reset();
			Graph = nullptr;
    	});
    }
};

#endif// WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS