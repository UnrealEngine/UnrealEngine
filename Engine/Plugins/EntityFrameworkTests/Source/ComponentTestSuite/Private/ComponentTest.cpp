// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentTestSuiteClasses.h"
#include "ComponentTestUtils.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "ExecutionManager.h"
#include "Misc/AutomationTest.h"
#include "TransformEntityComponent.h"

#define LOCTEXT_NAMESPACE "EntityTest"

#if WITH_AUTOMATION_WORKER

//----------------------------------------------------------------------//
// Core Entity tests 
//----------------------------------------------------------------------//
namespace FCoreComponentTest
{
	/*
	 
	BEGIN_DEFINE_SPEC(FComponentTemplateTestFixture, "SceneGraph.Entity.Component", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FComponentTemplateTestFixture)

	void FComponentTemplateTestFixture::Define()
	{
		BeforeEach([this]()
		{
		});

		Describe("TODO : ", [this]()
		{
			BeforeEach([this]()
			{
				// TODO: Setup
			});

			It("Create a build test", [this]()
			{
				//
			});

			AfterEach([this]()
			{
				// TODO: Reset
			});
		});

		AfterEach([this]()
		{
		});
	}
	*/

	BEGIN_DEFINE_SPEC(FComponentTemplateTestFixture, "SceneGraph.Entity.Component", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
		FExecutionManager* ExecutionManager;
		UWorld* World = nullptr;
		verse::entity* Entity = nullptr;
		verse::transform_component* TransComp = nullptr;
		verse::entity* IntermediateEntity = nullptr;
		verse::entity* ChildEntity = nullptr;
		verse::transform_component* ChildTransComp = nullptr;
		TFunction<FTransform(verse::transform_component*)> GetGlobalFTransformFunc;

		END_DEFINE_SPEC(FComponentTemplateTestFixture)

	void FComponentTemplateTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
			ExecutionManager = new FExecutionManager();
			check(ExecutionManager);
			UExecutionSubsystem::Get()->Override(*ExecutionManager);

			TestContext = new FEntityTestHelpers::FEntityTestContext();
			World = TestContext->TestWorld;
			check(World);
			Entity = NewObject<verse::entity>(World);
			check(Entity);
		});

		AfterEach([this]()
		{
			delete TestContext;
			TestContext = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
			
			UExecutionSubsystem::Get()->Reset();
			delete ExecutionManager;

		});

		Describe({"FTransform", "VerseTransform"}, [this](int32 TransformType)
		{
			BeforeEach([this, TransformType]()
			{
				switch(TransformType)
				{
					case 0:
						GetGlobalFTransformFunc = [](verse::transform_component* TransComp)
							{
								return TransComp->GetGlobalFTransform();
							};
						break;
					case 1:
						GetGlobalFTransformFunc = [](verse::transform_component* TransComp)
							{
								FVTransform GlobalTransform = TransComp->GetGlobalTransform();
								return VerseSpatialMath::GetFTransform(GlobalTransform);
							};
						break;
					default:
						checkf(false, TEXT("Unhandled case"));
						break;
				}
			});

			Describe({"Parent/Child", "Parent/Intermediate/Child", "Origin", "Origin On Intermediate"}, [this](int32 Iterator)
			{
				BeforeEach([this, Iterator]()
				{
					switch(Iterator)
					{
						case 0:
							UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform::Identity);

							ChildEntity = FEntityAutomationAccess::CreateEntity(Entity);
							check(ChildEntity);
							UE::SceneGraphAPI::SetGlobalFTransform(ChildEntity, FTransform::Identity);
							FEntityAutomationAccess::NotifyInitialize(Entity, World);
							break;
						case 1:
							UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform::Identity);

							IntermediateEntity = FEntityAutomationAccess::CreateEntity(Entity);
							check(IntermediateEntity);
							UE::SceneGraphAPI::SetGlobalFTransform(IntermediateEntity, FTransform::Identity);

							ChildEntity = FEntityAutomationAccess::CreateEntity(IntermediateEntity);
							check(ChildEntity);
							UE::SceneGraphAPI::SetGlobalFTransform(ChildEntity, FTransform::Identity);
							FEntityAutomationAccess::NotifyInitialize(Entity, World);
							break;
						case 2:
						{
							UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform::Identity);

							ChildEntity = NewObject<verse::entity>(World);
							check(ChildEntity);
							verse::entity_origin* Origin = NewObject<verse::entity_origin>(ChildEntity);
							Origin->SetEntityNative(Entity);
							UE::SceneGraphAPI::SetTransformOrigin(ChildEntity, Origin);
							UE::SceneGraphAPI::SetGlobalFTransform(ChildEntity, FTransform::Identity);
							FEntityAutomationAccess::NotifyInitialize(Entity, World);
							FEntityAutomationAccess::NotifyInitialize(ChildEntity, World);
							break;
						}
						case 3:
						{
							UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform::Identity);

							IntermediateEntity = FEntityAutomationAccess::CreateEntity(Entity);
							check(IntermediateEntity);
							UE::SceneGraphAPI::SetGlobalFTransform(IntermediateEntity, FTransform::Identity);

							ChildEntity = NewObject<verse::entity>(World);
							check(ChildEntity);
							verse::entity_origin* Origin = NewObject<verse::entity_origin>(ChildEntity);
							Origin->SetEntityNative(IntermediateEntity);
							UE::SceneGraphAPI::SetTransformOrigin(ChildEntity, Origin);
							UE::SceneGraphAPI::SetGlobalFTransform(ChildEntity, FTransform::Identity);
							FEntityAutomationAccess::NotifyInitialize(Entity, World);
							FEntityAutomationAccess::NotifyInitialize(ChildEntity, World);
							break;
						}
						default:
							checkf(false, TEXT("Unhandled case"));
							break;
					}

					TransComp = Entity->GetComponentByType<verse::transform_component>();
					check(TransComp);

					ChildTransComp = ChildEntity->GetComponentByType<verse::transform_component>();
					check(ChildTransComp);
				});

				It("Without Offset", [this]()
				{
					const FTransform StartTransform = FTransform::Identity;

					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expecting the transform to not have change position"),  GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));

					const FTransform NewParentTransform(FVector(10.0f, 20.0f, 30.0f));
					TransComp->SetGlobalFTransform(NewParentTransform);

					const FTransform ResultTransform = NewParentTransform;
					ENTITY_TEST_TRUE(TEXT("Expected the transform to move along with parent"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));

					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expected the transform to move along with parent"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));
				});

				It("With Offset", [this]()
				{
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));
					ChildTransComp->SetGlobalFTransform(StartTransform);

					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));

					const FTransform NewParentTransform = StartTransform;
					TransComp->SetGlobalFTransform(NewParentTransform);

					const FTransform ResultTransform = NewParentTransform + StartTransform;
					ENTITY_TEST_TRUE(TEXT("Expecting the transform to move along with parent"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));

					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expected the transform to move along with parent"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));
				});

				It("Set Global On Child", [this]()
				{
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));
					ChildTransComp->SetGlobalFTransform(StartTransform);

					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));

					const FTransform NewChildTransform = FTransform::Identity;
					ChildTransComp->SetGlobalFTransform(NewChildTransform);

					const FTransform ResultTransform = FTransform::Identity;
					ENTITY_TEST_TRUE(TEXT("Expecting the transform to not have change relative position yet"), ChildTransComp->GetLocalFTransform().GetLocation().Equals(ResultTransform.GetLocation()));

					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expected the transform to move along with parent"), ChildTransComp->GetLocalFTransform().GetLocation().Equals(ResultTransform.GetLocation()));
				});

				It("Set Global On Parent and Child", [this]()
				{
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));

					FExecutionManager::Get().Execute();

					TransComp->SetGlobalFTransform(StartTransform);
					ChildTransComp->SetGlobalFTransform(StartTransform);

					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(TransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(TransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));
				});

				It("Set Global On Parent and Local Child", [this]()
				{
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));

					FExecutionManager::Get().Execute();

					TransComp->SetGlobalFTransform(StartTransform);
					ChildTransComp->SetLocalFTransform(StartTransform);

					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(TransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(2.0 * StartTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(TransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(2.0 * StartTransform.GetLocation()));
				});

				It("Consuming a signal does not re-signal TransformChanged", [this, Iterator]()
				{
					// @Todo support when dependency is done with through the origin
					if (Iterator != 0)
					{
						return;
					}
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));

					FExecutionManager::Get().Execute();

					// The parent set's signal event marks the child's dependent chain
					TransComp->SetGlobalFTransform(StartTransform);

					const uint64 MarkedSerial = FExecutionManager::Get().GetSignalSerial(ChildTransComp->GetTransformChangedConnector());

					// The getter heal consumes the event: fresh value, no new TransformChanged signal
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to follow the parent"),
						GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));

					const uint64 AfterHealSerial = FExecutionManager::Get().GetSignalSerial(ChildTransComp->GetTransformChangedConnector());

					ENTITY_TEST_EQUAL(TEXT("Expecting the consumption heal to not re-signal TransformChanged"), AfterHealSerial, MarkedSerial);
				});

				It("Set during a pending signal re-signals TransformChanged", [this, Iterator]()
				{
					// @Todo support when dependency is done with through the origin
					if (Iterator != 0)
					{
						return;
					}
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));

					FExecutionManager::Get().Execute();

					TransComp->SetGlobalFTransform(StartTransform);

					const uint64 PendingSerial = FExecutionManager::Get().GetSignalSerial(ChildTransComp->GetTransformChangedConnector());

					// A genuine change during the pending window must stay serial-observable
					ChildTransComp->SetGlobalFTransform(FTransform(FVector(100.0f, 0.0f, 0.0f)));

					const uint64 AfterSetSerial = FExecutionManager::Get().GetSignalSerial(ChildTransComp->GetTransformChangedConnector());

					ENTITY_TEST_NOT_EQUAL(TEXT("Expecting a set during the pending window to signal TransformChanged"), AfterSetSerial, PendingSerial);
				});

				It("Losing the parent dependency re-signals TransformChanged", [this, Iterator]()
				{
					// @Todo support when dependency is done with through the origin
					if (Iterator != 0)
					{
						return;
					}
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));

					TransComp->SetGlobalFTransform(StartTransform);
					FExecutionManager::Get().Execute();

					// Consumed and quiet: the child's dependency chain has nothing pending
					const uint64 QuietSerial = FExecutionManager::Get().GetSignalSerial(ChildTransComp->GetTransformChangedConnector());

					// Removing the parent transform un-gates the child's UpdateTransforms; its next run keeps
					// the child's world position by rebasing Local - a change its dependents must hear about
					TransComp->RemoveFromEntity();
					FExecutionManager::Get().Execute();

					ENTITY_TEST_TRUE(TEXT("Expecting the child to keep its world position"),
						GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_NOT_EQUAL(TEXT("Expecting the structural refresh to signal TransformChanged"),
						FExecutionManager::Get().GetSignalSerial(ChildTransComp->GetTransformChangedConnector()), QuietSerial);
				});

				It("Add a Parent transform", [this, Iterator]()
				{
					// @Todo support when dependency is done with through the origin
					if (Iterator != 0)
					{
						return;
					}
					TransComp->RemoveFromEntity();
					FExecutionManager::Get().Execute();

					const FTransform ResultTransform = FTransform::Identity;
					ChildTransComp->SetGlobalFTransform(ResultTransform);
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));

					// Add the parent transform component
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));
					TransComp->SetGlobalFTransform(StartTransform);
					Entity->AddComponents( { TransComp } );
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to stay at same location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to stay at same location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(ResultTransform.GetLocation()));

					TransComp->SetGlobalFTransform(ResultTransform);
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to stay at - start location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(-StartTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to stay at - start location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(-StartTransform.GetLocation()));

				});

				It("Remove a Parent transform", [this, Iterator]()
				{
					// @Todo support when dependency is done with through the origin
					if (Iterator != 0)
					{
						return;
					}
					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));

					FExecutionManager::Get().Execute();
					TransComp->SetGlobalFTransform(StartTransform);
					ChildTransComp->SetGlobalFTransform(StartTransform);

					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(TransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the transform to be at specified offset"), GetGlobalFTransformFunc(TransComp).GetLocation().Equals(StartTransform.GetLocation()));
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be at specified offset"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));

					// Remove the parent transform
					TransComp->RemoveFromEntity();

					const FTransform ResultTransform = FTransform::Identity;
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to stay at same location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));
					FExecutionManager::Get().Execute();
					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to stay at same location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(StartTransform.GetLocation()));
				});


				AfterEach([this, Iterator]()
				{
					switch(Iterator)
					{
						case 0:
						case 1:
							FEntityAutomationAccess::NotifyUninitialize(Entity, World);
							break;
						case 2:
						case 3:
							FEntityAutomationAccess::NotifyUninitialize(Entity, World);
							FEntityAutomationAccess::NotifyUninitialize(ChildEntity, World);
							break;
						default:
							checkf(false, TEXT("Unhandled case"))
							break;				}
				});
			});

			Describe("Add 2 children and set transform immediately", [this]()
			{
				It("", [this]()
				{
					UE::SceneGraphAPI::SetLocalFTransform(Entity, FTransform::Identity);
					IntermediateEntity = FEntityAutomationAccess::CreateEntity(Entity);
					ChildEntity = FEntityAutomationAccess::CreateEntity(IntermediateEntity);
					UE::SceneGraphAPI::SetLocalFTransform(IntermediateEntity, FTransform::Identity);
					UE::SceneGraphAPI::SetLocalFTransform(ChildEntity, FTransform::Identity);

					FEntityAutomationAccess::NotifyInitialize(Entity, World);

					const FTransform StartTransform(FVector(10.0f, 20.0f, 30.0f));
					UE::SceneGraphAPI::SetLocalFTransform(IntermediateEntity, StartTransform);
					UE::SceneGraphAPI::SetLocalFTransform(ChildEntity, StartTransform);

					ChildTransComp = ChildEntity->GetComponentByType<verse::transform_component>();
					check(ChildTransComp);

					ENTITY_TEST_TRUE(TEXT("Expecting the child transform to be offseted by its parent location"), GetGlobalFTransformFunc(ChildTransComp).GetLocation().Equals(2.0*StartTransform.GetLocation()));
				});

				AfterEach([this]()
				{
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
				});
			});
		});

		Describe("GetComponentKeyType", [this]()
		{
			It("Ensure GetComponentKeyType for subtype of component with <final_super> is not the same as for base type", [this]()
			{
				const TSubclassOf<verse::component> ComponentKeyBase = verse::component::GetComponentKeyType(verse::component::StaticClass());
				const TSubclassOf<verse::component> ComponentKeySubtype = verse::component::GetComponentKeyType(verse::test_component_key_component_base::StaticClass());
				ENTITY_TEST_FALSE(TEXT("Expecting to get a different component key for base component type"), ComponentKeySubtype == ComponentKeyBase);
			});

			It("GetComponentKeyType for components inheriting from a subtype of a component with <final_super> ", [this]()
			{
				const TSubclassOf<verse::component> ComponentKeySubtype = verse::component::GetComponentKeyType(verse::test_component_key_component_base::StaticClass());
				const TSubclassOf<verse::component> ComponentKeySubtypeA = verse::component::GetComponentKeyType(verse::test_component_key_component_a::StaticClass());
				const TSubclassOf<verse::component> ComponentKeySubtypeB = verse::component::GetComponentKeyType(verse::test_component_key_component_b::StaticClass());
				ENTITY_TEST_TRUE(TEXT("Expecting to get base component key for base component type"), ComponentKeySubtypeA ==  ComponentKeySubtype);
				ENTITY_TEST_TRUE(TEXT("Expecting to get base component key for base component type"), ComponentKeySubtypeB == ComponentKeySubtype);
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
