// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/RelationManager.h"
#include "Mass/RelationObservers.h"
#include "Mass/TestableEnsures.h"
#include "MassEntityTestTypes.h"
#include "UObject/StrongObjectPtr.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::RelationRoleMapLifetime
{
	using namespace UE::Mass;

	struct FPolicyConfig
	{
		FName TypeName;
		ERemovalPolicy SubjectPolicy;
		ERemovalPolicy ObjectPolicy;
	};

	struct FRoleMapLifetimeTestBase : FEntityTestBase
	{
		/**
		 * Registers a fresh relation type using a fabricated relation tag struct.
		 * @param TypeName Base for the fabricated struct's name. Must be unique per call within a test run.
		 * @param SubjectPolicy Destruction policy for the Subject role.
		 * @param ObjectPolicy Destruction policy for the Object role.
		 * @param SubjectMapping Whether the Subject role gets a RoleMap container.
		 * @param ObjectMapping Whether the Object role gets a RoleMap container.
		 * @return Handle of the registered relation type.
		 */
		FTypeHandle RegisterRelationType(const FName TypeName, const ERemovalPolicy SubjectPolicy, const ERemovalPolicy ObjectPolicy
			, const EExternalMappingRequired SubjectMapping = EExternalMappingRequired::Default
			, const EExternalMappingRequired ObjectMapping = EExternalMappingRequired::Default)
		{
			UScriptStruct* NewStruct = NewObject<UScriptStruct>(GetTransientPackageAsObject()
				, FName(*FString::Printf(TEXT("Relation_%s"), *TypeName.ToString())), RF_Public);
			NewStruct->SetSuperStruct(FMassRelation::StaticStruct());
			// Nothing links a fabricated struct for us: this computes size and alignment and marks the C++ struct
			// ops as resolved, which UScriptStruct's accessors assert on.
			NewStruct->StaticLink(/*bRelinkExistingProperties=*/true);

			FRelationTypeTraits RelationTraits(NewStruct);
			RelationTraits.RoleTraits[static_cast<uint8>(ERelationRole::Subject)].DestructionPolicy = SubjectPolicy;
			RelationTraits.RoleTraits[static_cast<uint8>(ERelationRole::Subject)].bExclusive = false;
			RelationTraits.RoleTraits[static_cast<uint8>(ERelationRole::Subject)].RequiresExternalMapping = SubjectMapping;
			RelationTraits.RoleTraits[static_cast<uint8>(ERelationRole::Object)].DestructionPolicy = ObjectPolicy;
			RelationTraits.RoleTraits[static_cast<uint8>(ERelationRole::Object)].bExclusive = false;
			RelationTraits.RoleTraits[static_cast<uint8>(ERelationRole::Object)].RequiresExternalMapping = ObjectMapping;
			return EntityManager->GetTypeManager().RegisterType(MoveTemp(RelationTraits));
		}
	};

	struct FEntryRemovedOnRelationEntityDestruction : FRoleMapLifetimeTestBase
	{
		virtual bool InstantTest() override
		{
			const FTypeHandle RelationTypeHandle = RegisterRelationType("RoleMapEntityDestruction", ERemovalPolicy::CleanUp, ERemovalPolicy::CleanUp);
			AITEST_TRUE("Relation type has been registered", RelationTypeHandle.IsValid());

			FRelationManager& RelationManager = EntityManager->GetRelationManager();
			const FRelationData& RelationData = RelationManager.GetRelationDataChecked(RelationTypeHandle);

			const FMassEntityHandle SubjectEntity = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle ObjectEntityA = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle ObjectEntityB = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle RelationEntityA = RelationManager.CreateRelationInstance(RelationTypeHandle, SubjectEntity, ObjectEntityA);
			const FMassEntityHandle RelationEntityB = RelationManager.CreateRelationInstance(RelationTypeHandle, SubjectEntity, ObjectEntityB);
			EntityManager->FlushCommands();

			AITEST_TRUE("First relation instance has been created", RelationEntityA.IsValid());
			AITEST_TRUE("Second relation instance has been created", RelationEntityB.IsValid());
			AITEST_TRUE("Subject has a RoleMap entry after relation creation", RelationData.RoleMap.Contains(SubjectEntity));
			AITEST_TRUE("ObjectA has a RoleMap entry after relation creation", RelationData.RoleMap.Contains(ObjectEntityA));
			AITEST_TRUE("ObjectB has a RoleMap entry after relation creation", RelationData.RoleMap.Contains(ObjectEntityB));

			EntityManager->DestroyEntity(RelationEntityA);
			EntityManager->FlushCommands();

			AITEST_TRUE("Subject's RoleMap entry survives while its other relation instance still exists"
				, RelationData.RoleMap.Contains(SubjectEntity));
			AITEST_FALSE("ObjectA's RoleMap entry is removed along with its only relation instance", RelationData.RoleMap.Contains(ObjectEntityA));

			EntityManager->DestroyEntity(RelationEntityB);
			EntityManager->FlushCommands();

			AITEST_FALSE("Subject's RoleMap entry is removed along with its last relation instance", RelationData.RoleMap.Contains(SubjectEntity));
			AITEST_FALSE("ObjectB's RoleMap entry is removed along with its only relation instance", RelationData.RoleMap.Contains(ObjectEntityB));
			// Unlike the targeted Contains() checks above, Num() also catches entries left under keys this test never names.
			AITEST_EQUAL("RoleMap is fully drained", RelationData.RoleMap.Num(), 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FEntryRemovedOnRelationEntityDestruction, "System.Mass.Relations.RoleMap.EntryRemovedOnRelationEntityDestruction");

	struct FEntryRemovedOnRoleEntityDestruction : FRoleMapLifetimeTestBase
	{
		virtual bool InstantTest() override
		{
			// with matching elements and mappings (both null and Default here), matching policies produce a single both-role
			// observer while mismatched ones produce per-role observers,
			// so the three iterations exercise the combined CleanUp, per-role, and combined Destroy destruction lambdas
			const FPolicyConfig TestedConfigs[] = {
				{ "RoleMapRoleDestructionCleanUp", ERemovalPolicy::CleanUp, ERemovalPolicy::CleanUp }
				, { "RoleMapRoleDestructionDestroy", ERemovalPolicy::Destroy, ERemovalPolicy::CleanUp }
				, { "RoleMapRoleDestructionDestroyBoth", ERemovalPolicy::Destroy, ERemovalPolicy::Destroy }
			};

			for (const FPolicyConfig& Config : TestedConfigs)
			{
				const FTypeHandle RelationTypeHandle = RegisterRelationType(Config.TypeName, Config.SubjectPolicy, Config.ObjectPolicy);
				AITEST_TRUE("Relation type has been registered", RelationTypeHandle.IsValid());

				FRelationManager& RelationManager = EntityManager->GetRelationManager();
				const FRelationData& RelationData = RelationManager.GetRelationDataChecked(RelationTypeHandle);

				const FMassEntityHandle SubjectEntity = EntityManager->CreateEntity(IntsArchetype);
				const FMassEntityHandle ObjectEntity = EntityManager->CreateEntity(IntsArchetype);
				const FMassEntityHandle OuterSubjectEntity = EntityManager->CreateEntity(IntsArchetype);
				// SubjectEntity plays both roles. Under the mismatched-policy config its two role containers drain in separate
				// per-role observers, and IsEmpty() gating defers removing the entry until both are empty.
				const FMassEntityHandle RelationEntity = RelationManager.CreateRelationInstance(RelationTypeHandle, SubjectEntity, ObjectEntity);
				const FMassEntityHandle OuterRelationEntity = RelationManager.CreateRelationInstance(RelationTypeHandle, OuterSubjectEntity
					, SubjectEntity);
				EntityManager->FlushCommands();

				AITEST_TRUE("Relation instance has been created", RelationEntity.IsValid());
				AITEST_TRUE("Outer relation instance has been created", OuterRelationEntity.IsValid());
				AITEST_TRUE("Subject has a RoleMap entry after relation creation", RelationData.RoleMap.Contains(SubjectEntity));
				AITEST_TRUE("Object has a RoleMap entry after relation creation", RelationData.RoleMap.Contains(ObjectEntity));
				AITEST_TRUE("OuterSubject has a RoleMap entry after relation creation", RelationData.RoleMap.Contains(OuterSubjectEntity));

				EntityManager->DestroyEntity(SubjectEntity);
				EntityManager->FlushCommands();

				AITEST_FALSE("Subject's RoleMap entry is removed when the subject entity is destroyed", RelationData.RoleMap.Contains(SubjectEntity));
				AITEST_FALSE("Object's RoleMap entry is removed once the relation instance destruction cascades"
					, RelationData.RoleMap.Contains(ObjectEntity));
				AITEST_FALSE("OuterSubject's RoleMap entry is removed once the outer relation instance destruction cascades"
					, RelationData.RoleMap.Contains(OuterSubjectEntity));
				AITEST_EQUAL("RoleMap is fully drained", RelationData.RoleMap.Num(), 0);

				AITEST_TRUE("Object entity outlives the subject exactly when the subject policy is not Destroy"
					, EntityManager->IsEntityValid(ObjectEntity) == (Config.SubjectPolicy != ERemovalPolicy::Destroy));
				AITEST_TRUE("OuterSubject entity outlives the subject exactly when the object policy is not Destroy"
					, EntityManager->IsEntityValid(OuterSubjectEntity) == (Config.ObjectPolicy != ERemovalPolicy::Destroy));
			}

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FEntryRemovedOnRoleEntityDestruction, "System.Mass.Relations.RoleMap.EntryRemovedOnRoleEntityDestruction");

	struct FMissingEntryOnRoleEntityDestruction : FRoleMapLifetimeTestBase
	{
		virtual bool InstantTest() override
		{
			const FPolicyConfig TestedConfigs[] = {
				{ "RoleMapMissingEntryCleanUp", ERemovalPolicy::CleanUp, ERemovalPolicy::CleanUp }
				, { "RoleMapMissingEntryDestroy", ERemovalPolicy::Destroy, ERemovalPolicy::CleanUp }
				, { "RoleMapMissingEntryDestroyBoth", ERemovalPolicy::Destroy, ERemovalPolicy::Destroy }
			};

			for (const FPolicyConfig& Config : TestedConfigs)
			{
				const FTypeHandle RelationTypeHandle = RegisterRelationType(Config.TypeName, Config.SubjectPolicy, Config.ObjectPolicy);
				AITEST_TRUE("Relation type has been registered", RelationTypeHandle.IsValid());

				FRelationManager& RelationManager = EntityManager->GetRelationManager();
				const FRelationData& RelationData = RelationManager.GetRelationDataChecked(RelationTypeHandle);

				// Neither role declares an Element, so the role-destruction observers watch the relation tag. Hand-adding it
				// reproduces user code that tags an entity without going through CreateRelationInstance, leaving no RoleMap entry.
				const FMassEntityHandle TaggedEntity = EntityManager->CreateEntity(IntsArchetype);
				EntityManager->AddElementToEntity(TaggedEntity, RelationTypeHandle.GetScriptStruct());
				EntityManager->FlushCommands();

				AITEST_FALSE("Hand-tagged entity has no RoleMap entry", RelationData.RoleMap.Contains(TaggedEntity));

				EntityManager->DestroyEntity(TaggedEntity);
				EntityManager->FlushCommands();

				AITEST_FALSE("Hand-tagged entity has been destroyed", EntityManager->IsEntityValid(TaggedEntity));
				AITEST_EQUAL("RoleMap remains empty", RelationData.RoleMap.Num(), 0);
			}

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FMissingEntryOnRoleEntityDestruction, "System.Mass.Relations.RoleMap.MissingEntryOnRoleEntityDestruction");

	/**
	 * UMassRelationRoleDestruction::RelationRole is protected and can only be set by AddObserverInstances, which
	 * discards the configuration verdict. A using-declaration exposes it so &FRoleAccess::RelationRole is a
	 * pointer-to-member of UMassRelationRoleDestruction, letting the test drive the role directly; FRoleAccess itself is never instantiated.
	 */
	struct FRoleAccess : UMassRelationRoleDestruction
	{
		using UMassRelationRoleDestruction::RelationRole;
	};

	struct FRoleMapMappingConfig
	{
		FName TypeName;
		EExternalMappingRequired SubjectMapping;
		EExternalMappingRequired ObjectMapping;
		/** MAX configures the single observer that handles both sides. */
		ERelationRole Role;
		ERemovalPolicy Policy;
		bool bExpectedAccepted;
		/** Refusals logged for this type, by registration's own observers plus the direct ConfigureRelationObserver call. */
		int32 ExpectedRefusalReports;
	};

	struct FObserverRefusedWhenRoleMappingMissing : FRoleMapLifetimeTestBase
	{
		virtual bool InstantTest() override
		{
			// RequiresExternalMapping always gates the opposite role's container, and additionally the observed role's when one
			// observer covers both sides or splices; the accepted configs pin the predicate's indices, the refused ones its conjunction.
			// Partially mapped types register per-role observers, one of which is refused (both under Splice),
			// so the expected report counts pin registration's refusals as well as the direct calls'.
			const FRoleMapMappingConfig TestedConfigs[] = {
				{ "RefusalBothRolesObjectMapped", EExternalMappingRequired::No, EExternalMappingRequired::Yes
					, ERelationRole::MAX, ERemovalPolicy::Destroy, false, 2 }
				, { "RefusalBothRolesSubjectMapped", EExternalMappingRequired::Yes, EExternalMappingRequired::No
					, ERelationRole::MAX, ERemovalPolicy::Destroy, false, 2 }
				, { "RefusalBothRolesCleanUp", EExternalMappingRequired::No, EExternalMappingRequired::Yes
					, ERelationRole::MAX, ERemovalPolicy::CleanUp, false, 2 }
				, { "RefusalBothRolesMapped", EExternalMappingRequired::Yes, EExternalMappingRequired::Yes
					, ERelationRole::MAX, ERemovalPolicy::Destroy, true, 0 }
				// per-role CleanUp and Destroy: only the opposite role's container is read, so the observed role's trait is irrelevant
				, { "RefusalSubjectRoleObjectMapped", EExternalMappingRequired::No, EExternalMappingRequired::Yes
					, ERelationRole::Subject, ERemovalPolicy::CleanUp, true, 1 }
				, { "RefusalObjectRoleObjectMapped", EExternalMappingRequired::No, EExternalMappingRequired::Yes
					, ERelationRole::Object, ERemovalPolicy::CleanUp, false, 2 }
				, { "RefusalSubjectRoleDestroy", EExternalMappingRequired::No, EExternalMappingRequired::Yes
					, ERelationRole::Subject, ERemovalPolicy::Destroy, true, 1 }
				// Splice reads both containers whichever role it was created for
				, { "RefusalSubjectRoleSplice", EExternalMappingRequired::No, EExternalMappingRequired::Yes
					, ERelationRole::Subject, ERemovalPolicy::Splice, false, 3 }
			};

			// the scope turns each refusal into a LogMassTestableEnsures warning, counted per type through the expected messages
			FInProgressTestScope TestScope;

			for (const FRoleMapMappingConfig& Config : TestedConfigs)
			{
				// AddExpectedMessage reads 0 occurrences as "at least once", so a config expecting no report registers nothing
				// and relies on bAccepted alone
				if (Config.ExpectedRefusalReports > 0)
				{
					// the trailing colon keeps one type's pattern from matching another type whose name it prefixes
					GetTestRunner().AddExpectedMessagePlain(FString::Printf(TEXT("Relation type Relation_%s:"), *Config.TypeName.ToString())
						, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, Config.ExpectedRefusalReports);
				}

				const FTypeHandle RelationTypeHandle = RegisterRelationType(Config.TypeName, Config.Policy, Config.Policy
					, Config.SubjectMapping, Config.ObjectMapping);
				AITEST_TRUE("Relation type has been registered", RelationTypeHandle.IsValid());

				const FRelationData& RelationData = EntityManager->GetRelationManager().GetRelationDataChecked(RelationTypeHandle);

				TStrongObjectPtr<UMassRelationRoleDestruction> Observer(NewObject<UMassRelationRoleDestruction>());
				Observer.Get()->*(&FRoleAccess::RelationRole) = Config.Role;

				const bool bAccepted = Observer->ConfigureRelationObserver(RelationTypeHandle, RelationData.Traits);
				AITEST_TRUE(FString::Printf(TEXT("%s: observer accepted exactly when every RoleMap container it reads is mapped")
					, *Config.TypeName.ToString()), bAccepted == Config.bExpectedAccepted);
			}

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FObserverRefusedWhenRoleMappingMissing, "System.Mass.Relations.RoleMap.ObserverRefusedWhenRoleMappingMissing");

	struct FPartialMappingKeepsMappedSideCleanUp : FRoleMapLifetimeTestBase
	{
		virtual bool InstantTest() override
		{
			// matching policies on a partially mapped type still get per-role observers: the Subject-role one is refused, since
			// the Object role is unmapped, while the Object-role one reads the mapped Subject container and applies CleanUp
			FInProgressTestScope TestScope;
			GetTestRunner().AddExpectedMessagePlain(TEXT("Relation type Relation_RoleMapPartialMapping:")
				, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

			const FTypeHandle RelationTypeHandle = RegisterRelationType("RoleMapPartialMapping", ERemovalPolicy::CleanUp, ERemovalPolicy::CleanUp
				, EExternalMappingRequired::Yes, EExternalMappingRequired::No);
			AITEST_TRUE("Relation type has been registered", RelationTypeHandle.IsValid());

			FRelationManager& RelationManager = EntityManager->GetRelationManager();
			const FRelationData& RelationData = RelationManager.GetRelationDataChecked(RelationTypeHandle);

			const FMassEntityHandle SubjectEntity = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle ObjectEntity = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle RelationEntity = RelationManager.CreateRelationInstance(RelationTypeHandle, SubjectEntity, ObjectEntity);
			EntityManager->FlushCommands();

			AITEST_TRUE("Relation instance has been created", RelationEntity.IsValid());
			AITEST_TRUE("Object has a RoleMap entry holding its subject", RelationData.RoleMap.Contains(ObjectEntity));
			AITEST_FALSE("Subject has no RoleMap entry, its objects are unmapped", RelationData.RoleMap.Contains(SubjectEntity));

			EntityManager->DestroyEntity(ObjectEntity);
			EntityManager->FlushCommands();

			AITEST_FALSE("Relation entity is destroyed along with the object", EntityManager->IsEntityValid(RelationEntity));
			AITEST_TRUE("Subject survives the object's CleanUp policy", EntityManager->IsEntityValid(SubjectEntity));
			AITEST_EQUAL("RoleMap is fully drained", RelationData.RoleMap.Num(), 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FPartialMappingKeepsMappedSideCleanUp, "System.Mass.Relations.RoleMap.PartialMappingKeepsMappedSideCleanUp");

	struct FDestroySparesReusedPartnerIndex : FRoleMapLifetimeTestBase
	{
		virtual bool InstantTest() override
		{
			// the Object's CleanUp only defers the relation entity's destruction, so until the flush the Subject's container still
			// holds a handle to the Object's index, which the next created entity takes over
			const FTypeHandle RelationTypeHandle = RegisterRelationType("RoleMapReusedPartnerIndex"
				, ERemovalPolicy::Destroy, ERemovalPolicy::CleanUp);
			AITEST_TRUE("Relation type has been registered", RelationTypeHandle.IsValid());

			FRelationManager& RelationManager = EntityManager->GetRelationManager();
			const FRelationData& RelationData = RelationManager.GetRelationDataChecked(RelationTypeHandle);

			const FMassEntityHandle SubjectEntity = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle ObjectEntity = EntityManager->CreateEntity(IntsArchetype);
			const FMassEntityHandle RelationEntity = RelationManager.CreateRelationInstance(RelationTypeHandle, SubjectEntity, ObjectEntity);
			EntityManager->FlushCommands();
			AITEST_TRUE("Relation instance has been created", RelationEntity.IsValid());

			EntityManager->DestroyEntity(ObjectEntity);
			const FMassEntityHandle UnrelatedEntity = EntityManager->CreateEntity(IntsArchetype);
			AITEST_EQUAL("Unrelated entity reuses the destroyed object's index", UnrelatedEntity.Index, ObjectEntity.Index);
			AITEST_TRUE("Relation entity's destruction is still pending", EntityManager->IsEntityValid(RelationEntity));
			AITEST_TRUE("Subject's RoleMap entry still holds the handle to the object's index", RelationData.RoleMap.Contains(SubjectEntity));

			EntityManager->DestroyEntity(SubjectEntity);
			EntityManager->FlushCommands();

			AITEST_TRUE("Unrelated entity on the reused index survives the subject's Destroy policy", EntityManager->IsEntityValid(UnrelatedEntity));
			AITEST_FALSE("Relation entity has been destroyed", EntityManager->IsEntityValid(RelationEntity));
			AITEST_EQUAL("RoleMap is fully drained", RelationData.RoleMap.Num(), 0);

			return true;
		}
	};
	IMPLEMENT_AI_INSTANT_TEST(FDestroySparesReusedPartnerIndex, "System.Mass.Relations.RoleMap.DestroySparesReusedPartnerIndex");

} // namespace UE::Mass::Test::RelationRoleMapLifetime

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
