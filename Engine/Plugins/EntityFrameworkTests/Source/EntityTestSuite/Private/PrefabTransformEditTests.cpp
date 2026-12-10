// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestBase.h"

#include "Entity.h"
#include "HAL/PlatformTime.h"
#include "TransformElements.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FPrefabTests
{

BEGIN_DEFINE_DERIVED_SPEC(FPrefabTransformEditTestsFixture, FPrefabTestsBaseFixture,
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// Live transform_component objects the test adds, so that a scan of every object of the class is measurable.
	static constexpr int32 NumExtraTransformComponents = 20000;
	static constexpr int32 NumDragSteps = 8;
	static constexpr int32 NumRepetitions = 3;
	// Editing a prefab's entity (edit in place) should cost about what editing an instance costs.
	static constexpr double MaxArchetypeToInstanceRatio = 10.0;

	TArray<TStrongObjectPtr<verse::transform_component>> ExtraTransformComponents;

	// Milliseconds for NumDragSteps interactive translation steps and the final notification, as a gizmo drag does them.
	static double TimeDrag(verse::transform_component* TransformComponent, double& OutReleaseMs)
	{
		const FTransform StartTransform = TransformComponent->GetLocalFTransform();
		double StepsMs = TNumericLimits<double>::Max();
		OutReleaseMs = TNumericLimits<double>::Max();
		for (int32 Repetition = 0; Repetition < NumRepetitions; ++Repetition)
		{
			const uint64 StepsStart = FPlatformTime::Cycles64();
			for (int32 Step = 1; Step <= NumDragSteps; ++Step)
			{
				FTransform StepTransform = StartTransform;
				StepTransform.AddToTranslation(FVector(10.0 * Step, 0.0, 0.0));
				UE::SceneGraphAPI::SetLocalTransformOnComponent(TransformComponent, StepTransform, ETransformElements::Translation, /*bInteractive*/ true);
			}
			const uint64 ReleaseStart = FPlatformTime::Cycles64();
			UE::SceneGraphAPI::NotifyTransformEditComplete(TransformComponent);
			const uint64 ReleaseEnd = FPlatformTime::Cycles64();

			StepsMs = FMath::Min(StepsMs, FPlatformTime::ToMilliseconds64(ReleaseStart - StepsStart));
			OutReleaseMs = FMath::Min(OutReleaseMs, FPlatformTime::ToMilliseconds64(ReleaseEnd - ReleaseStart));
			UE::SceneGraphAPI::SetLocalTransformOnComponent(TransformComponent, StartTransform);
		}
		return StepsMs;
	}

END_DEFINE_DERIVED_SPEC(FPrefabTransformEditTestsFixture)

void FPrefabTransformEditTestsFixture::Define()
{
	Describe("TransformEdit", [this]()
	{
		BeforeEach([this]()
		{
			GCObject = MakeUnique<FPrefabTestsGCObject>(this);
			CreateNestedPrefab(OuterPrefab, InnerPrefab);
			if (OuterPrefab)
			{
				MutatePrefab(OuterPrefab, [](verse::entity* CDO)
				{
					for (const TNonNullPtr<verse::entity> InnerArchetype : CDO->GetEntities())
					{
						if (!InnerArchetype->GetComponentByType<verse::transform_component>())
						{
							UE::SceneGraphAPI::AddComponent(InnerArchetype.Get(), NewObject<verse::transform_component>(InnerArchetype.Get(), NAME_None, RF_Transactional | RF_Public | RF_ArchetypeObject));
						}
					}
				});
				OuterInstance = CreateEntity(OuterPrefab, TEXT("OuterInstance"));
			}

			ExtraTransformComponents.Reserve(NumExtraTransformComponents);
			for (int32 Index = 0; Index < NumExtraTransformComponents; ++Index)
			{
				ExtraTransformComponents.Emplace(NewObject<verse::transform_component>(GetInstancePackage()));
			}
		});

		AfterEach([this]()
		{
			ExtraTransformComponents.Empty();
			OuterInstance = nullptr;
			QueuePrefabForDelete(OuterPrefab);
			QueuePrefabForDelete(InnerPrefab);
			for (UObject* CreatedPrefab : CreatedPrefabs)
			{
				QueuePrefabForDelete(CreatedPrefab);
			}
			CreatedPrefabs.Empty();
			OuterPrefab = nullptr;
			InnerPrefab = nullptr;

			GCObject->AddReferencedObjectsOrConfirmNull(nullptr);
			GCObject.Reset();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			FlushPendingPrefabDeletes();
		});

		It("Dragging an entity of a prefab costs about as much as dragging an instance of it", [this]()
		{
			ENTITY_TEST_NOT_NULL(TEXT("Expecting the outer prefab instance."), OuterInstance.Get());
			if (!OuterPrefab || !OuterInstance)
			{
				return;
			}

			verse::entity* OuterCDO = OuterPrefab->GeneratedClass->GetDefaultObject<verse::entity>();
			ENTITY_TEST_EQUAL(TEXT("Expecting one entity in the outer prefab."), OuterCDO->GetEntities().Num(), 1);
			ENTITY_TEST_EQUAL(TEXT("Expecting one sub-entity on the outer instance."), OuterInstance->GetEntities().Num(), 1);
			if (OuterCDO->GetEntities().Num() != 1 || OuterInstance->GetEntities().Num() != 1)
			{
				return;
			}

			verse::transform_component* ArchetypeTransform = OuterCDO->GetEntities()[0]->GetComponentByType<verse::transform_component>();
			verse::transform_component* InstanceTransform = OuterInstance->GetEntities()[0]->GetComponentByType<verse::transform_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a transform component on the prefab's entity."), ArchetypeTransform);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a transform component on the instance's sub-entity."), InstanceTransform);
			if (!ArchetypeTransform || !InstanceTransform)
			{
				return;
			}

			// Edit in place drags the prefab's own entities: archetypes that use overridable serialization.
			ENTITY_TEST_TRUE(TEXT("Expecting the prefab's transform component to be an archetype."), ArchetypeTransform->HasAnyFlags(RF_ArchetypeObject));
			ENTITY_TEST_TRUE(TEXT("Expecting overridable serialization on the prefab's transform component."), FOverridableManager::Get().IsEnabled(ArchetypeTransform));
			ENTITY_TEST_FALSE(TEXT("Expecting the instance's transform component not to be an archetype."), InstanceTransform->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject));

			double InstanceReleaseMs = 0.0;
			const double InstanceStepsMs = TimeDrag(InstanceTransform, InstanceReleaseMs);
			double ArchetypeReleaseMs = 0.0;
			const double ArchetypeStepsMs = TimeDrag(ArchetypeTransform, ArchetypeReleaseMs);

			// A floor keeps the ratio meaningful when the instance timings are too small to measure.
			constexpr double FloorMs = 0.05;
			const double StepsRatio = ArchetypeStepsMs / FMath::Max(InstanceStepsMs, FloorMs);
			const double ReleaseRatio = ArchetypeReleaseMs / FMath::Max(InstanceReleaseMs, FloorMs);
			AddInfo(FString::Printf(TEXT("%d drag steps: prefab entity %.3f ms, instance %.3f ms (ratio %.1f). Release: prefab entity %.3f ms, instance %.3f ms (ratio %.1f)."),
				NumDragSteps, ArchetypeStepsMs, InstanceStepsMs, StepsRatio, ArchetypeReleaseMs, InstanceReleaseMs, ReleaseRatio));

			ENTITY_TEST_SMALLER_THAN_OR_EQUAL(TEXT("Drag steps on a prefab's entity should not scan every live transform component"), StepsRatio, MaxArchetypeToInstanceRatio);
			ENTITY_TEST_SMALLER_THAN_OR_EQUAL(TEXT("Releasing a drag of a prefab's entity should not scan every live transform component"), ReleaseRatio, MaxArchetypeToInstanceRatio);
		});
	});
}

} // namespace FPrefabTests

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
