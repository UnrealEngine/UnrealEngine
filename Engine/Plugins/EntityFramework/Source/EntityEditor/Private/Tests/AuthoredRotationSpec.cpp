// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Entity.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "ScopedTransaction.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UObjectGlobals.h"
#include "VersePropertyStateTracking.h"
#include "VerseVM/VVMNames.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AuthoredRotationSpec
{
	FProperty* LocalTransformProperty()
	{
		return verse::transform_component::StaticClass()->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")));
	}

	FProperty* TransformRotationProperty()
	{
		return StaticStruct<FVTransform>()->FindPropertyByName(::Verse::Names::VersePropToUEFName(TEXT("Rotation")));
	}

	const FProperty* RotationMemberProperty(const TCHAR* MemberName)
	{
		const UScriptStruct* Struct = StaticStruct<FVRotation>();
		const FProperty* Mangled = Struct->FindPropertyByName(::Verse::Names::VersePropToUEFName(MemberName));
		return Mangled ? Mangled : Struct->FindPropertyByName(FName(MemberName));
	}

	const FProperty* QuaternionProperty()
	{
		return RotationMemberProperty(TEXT("Quaternion"));
	}

	const FProperty* AuthoredEulerProperty()
	{
		return RotationMemberProperty(TEXT("AuthoredEulerDegrees"));
	}

	FQuat QuatFromEuler(const FVVector3& EulerDegrees)
	{
		FVRotation Rotation;
		VerseSpatialMath::SetAuthoredEuler(Rotation, EulerDegrees);
		return Rotation.Quaternion;
	}

	bool DoesEulerMatch(const FVVector3& EulerDegrees, const FQuat& Quat)
	{
		return VerseSpatialMath::IsSameRotation(QuatFromEuler(EulerDegrees), Quat.GetNormalized(), 1e-9);
	}

	FPropertyVisitorPath LocalRotationPath()
	{
		FPropertyVisitorPath Path;
		Path.Push(FPropertyVisitorInfo(LocalTransformProperty()));
		Path.Push(FPropertyVisitorInfo(TransformRotationProperty()));
		return Path;
	}

	FPropertyVisitorPath WithChild(FPropertyVisitorPath Path, const FProperty* Child)
	{
		Path.Push(FPropertyVisitorInfo(Child));
		return Path;
	}

	FPropertyVisitorPath LocalTransformPath()
	{
		FPropertyVisitorPath Path;
		Path.Push(FPropertyVisitorInfo(LocalTransformProperty()));
		return Path;
	}

	FPropertyVisitorPath LocalTransformMemberPath(const TCHAR* MemberName)
	{
		FPropertyVisitorPath Path;
		Path.Push(FPropertyVisitorInfo(LocalTransformProperty()));
		Path.Push(FPropertyVisitorInfo(StaticStruct<FVTransform>()->FindPropertyByName(::Verse::Names::VersePropToUEFName(MemberName))));
		return Path;
	}

	FVRotation& LocalRotation(verse::transform_component* Component)
	{
		return *TransformRotationProperty()->ContainerPtrToValuePtr<FVRotation>(LocalTransformProperty()->ContainerPtrToValuePtr<void>(Component));
	}

	bool IsOverridden(verse::transform_component* Component, const FPropertyVisitorPath& Path)
	{
		return FOverridableManager::Get().GetOverriddenPropertyOperation(Component, Path) != EOverriddenPropertyOperation::None;
	}

	bool HasOwnOverride(verse::transform_component* Component, const FPropertyVisitorPath& Path)
	{
		bool bInherited = false;
		return FOverridableManager::Get().GetOverriddenPropertyOperation(Component, Path, &bInherited) != EOverriddenPropertyOperation::None && !bInherited;
	}

	// The post-edit broadcast that ends every details panel and gizmo rotation edit, which FOverridableManager turns into overrides
	void NotifyRotationEdited(verse::transform_component* Component)
	{
		FEditPropertyChain Chain;
		Chain.AddTail(LocalTransformProperty());
		Chain.AddTail(TransformRotationProperty());
		FPropertyChangedEvent Event(TransformRotationProperty(), EPropertyChangeType::ValueSet);
		FPropertyChangedChainEvent ChainEvent(Chain, Event);
		FCoreUObjectDelegates::OnPostObjectPropertyChanged.Broadcast(Component, ChainEvent);
	}

	bool DisplaysEuler(const FVRotation& Rotation, const FVVector3& EulerDegrees)
	{
		return VerseSpatialMath::IsEqual(VerseSpatialMath::GetDisplayEulerDegrees(Rotation), EulerDegrees, 1e-6);
	}
}

BEGIN_DEFINE_SPEC(FAuthoredRotationSpec, TEXT("System.Engine.EntityFramework.AuthoredRotation"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UPackage* Package = nullptr;
	verse::transform_component* Archetype = nullptr;

	verse::transform_component* MakeInstanceOf(verse::transform_component* Template)
	{
		verse::transform_component* Instance = NewObject<verse::transform_component>(Package, NAME_None, RF_Transactional, Template);
		FOverridableManager::Get().Enable(Instance);
		return Instance;
	}

	TArray<uint8> Save(verse::transform_component* Component)
	{
		TArray<uint8> Bytes;
		FObjectWriter Writer(Component, Bytes);
		return Bytes;
	}

	void Load(verse::transform_component* Component, const TArray<uint8>& Bytes)
	{
		FObjectReader Reader(Component, Bytes);
	}
END_DEFINE_SPEC(FAuthoredRotationSpec)

void FAuthoredRotationSpec::Define()
{
	using namespace UE::AuthoredRotationSpec;
	using namespace VerseSpatialMath;

	BeforeEach([this]()
	{
		Package = CreatePackage(*FString::Printf(TEXT("/Temp/AuthoredRotationSpec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		Archetype = NewObject<verse::transform_component>(Package, NAME_None, RF_Transactional);
	});

	AfterEach([this]()
	{
		Archetype = nullptr;
		Package = nullptr;
	});

	Describe(TEXT("AuthoredEulerDegrees property"), [this]()
	{
		It(TEXT("is editor-only and not replicated"), [this]()
		{
			const FProperty* Euler = AuthoredEulerProperty();
			if (!TestNotNull(TEXT("AuthoredEulerDegrees property"), Euler))
			{
				return;
			}
			TestTrue(TEXT("Editor only"), Euler->HasAnyPropertyFlags(CPF_EditorOnly));
			TestTrue(TEXT("Not replicated"), Euler->HasAnyPropertyFlags(CPF_RepSkip));
			TestNotNull(TEXT("Quaternion property"), QuaternionProperty());
		});
	});

	Describe(TEXT("Override marking"), [this]()
	{
		It(TEXT("a rotation edit notification overrides both members"), [this]()
		{
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			SetAuthoredEuler(LocalRotation(Instance), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			NotifyRotationEdited(Instance);
			TestTrue(TEXT("Euler has its own override"), HasOwnOverride(Instance, WithChild(LocalRotationPath(), AuthoredEulerProperty())));
			TestTrue(TEXT("Quaternion has its own override"), HasOwnOverride(Instance, WithChild(LocalRotationPath(), QuaternionProperty())));
		});

		It(TEXT("undo restores the previous values and override state"), [this]()
		{
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			const FQuat QuaternionBefore = LocalRotation(Instance).Quaternion;
			const FText TransactionTitle = FText::FromString(TEXT("AuthoredRotationSpec"));
			{
				FScopedTransaction Transaction(TransactionTitle);
				Instance->Modify();
				SetAuthoredEuler(LocalRotation(Instance), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
				NotifyRotationEdited(Instance);
			}
			if (!TestEqual(TEXT("Newest undo entry is this transaction"), GEditor->Trans->GetUndoContext().Title.ToString(), TransactionTitle.ToString())
				|| !TestTrue(TEXT("Undo succeeded"), GEditor->UndoTransaction()))
			{
				return;
			}
			TestFalse(TEXT("Euler unset"), LocalRotation(Instance).AuthoredEulerDegrees.IsSet());
			TestFalse(TEXT("Euler not overridden"), IsOverridden(Instance, WithChild(LocalRotationPath(), AuthoredEulerProperty())));
			TestTrue(TEXT("Quaternion restored"), LocalRotation(Instance).Quaternion.Equals(QuaternionBefore, 1e-9));

			if (!TestTrue(TEXT("Redo succeeded"), GEditor->RedoTransaction()))
			{
				return;
			}
			const FVRotation& Redone = LocalRotation(Instance);
			TestTrue(TEXT("Euler set again"), Redone.AuthoredEulerDegrees.IsSet() && *Redone.AuthoredEulerDegrees == MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			TestTrue(TEXT("Euler overridden again"), IsOverridden(Instance, WithChild(LocalRotationPath(), AuthoredEulerProperty())));
			TestTrue(TEXT("Quaternion overridden again"), IsOverridden(Instance, WithChild(LocalRotationPath(), QuaternionProperty())));
		});
	});

	Describe(TEXT("Struct comparison"), [this]()
	{
		It(TEXT("CompareScriptStruct ignores authored Euler"), [this]()
		{
			FVRotation A;
			FVRotation B;
			SetAuthoredEuler(A, MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			SetAuthoredEuler(B, MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			B.Quaternion = A.Quaternion;
			TestTrue(TEXT("Rotations compare equal"), StaticStruct<FVRotation>()->CompareScriptStruct(&A, &B, PPF_None));

			FVTransform TransformA;
			FVTransform TransformB;
			TransformA.Rotation = A;
			TransformB.Rotation = B;
			TestTrue(TEXT("Transforms compare equal"), StaticStruct<FVTransform>()->CompareScriptStruct(&TransformA, &TransformB, PPF_None));
		});
	});

	Describe(TEXT("Load"), [this]()
	{
		auto RoundTripsAuthored = [this](const FVVector3& Euler)
		{
			SetAuthoredEuler(LocalRotation(Archetype), MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			SetAuthoredEuler(LocalRotation(Instance), Euler);
			NotifyRotationEdited(Instance);
			const TArray<uint8> Bytes = Save(Instance);

			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			const FVRotation& Rotation = LocalRotation(Loaded);
			TestTrue(TEXT("Euler kept exactly"), Rotation.AuthoredEulerDegrees.IsSet() && *Rotation.AuthoredEulerDegrees == Euler);
			TestTrue(TEXT("Quaternion derived"), DoesEulerMatch(Euler, Rotation.Quaternion));
			TestTrue(TEXT("Quaternion overridden"), IsOverridden(Loaded, WithChild(LocalRotationPath(), QuaternionProperty())));
		};

		It(TEXT("keeps a typed gimbal triple"), [RoundTripsAuthored]() { RoundTripsAuthored(MakeLUFEulerDegrees(26.565051, -90.0, -26.565051)); });
		It(TEXT("keeps Up beyond 90"), [RoundTripsAuthored]() { RoundTripsAuthored(MakeLUFEulerDegrees(0.0, 120.0, 0.0)); });
		It(TEXT("keeps winding"), [RoundTripsAuthored]() { RoundTripsAuthored(MakeLUFEulerDegrees(0.0, 390.0, 0.0)); });
		It(TEXT("keeps an arbitrary orientation"), [RoundTripsAuthored]() { RoundTripsAuthored(MakeLUFEulerDegrees(10.0, 75.0, -40.0)); });

		It(TEXT("keeps a legacy quaternion override under an archetype that gained Euler"), [this]()
		{
			verse::transform_component* LegacyArchetype = NewObject<verse::transform_component>(Package, NAME_None, RF_Transactional);
			LocalRotation(LegacyArchetype).Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(LegacyArchetype);
			LocalRotation(Instance).Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 90.0, 0.0));
			FOverridableManager::Get().OverrideProperty(Instance, WithChild(LocalRotationPath(), QuaternionProperty()));
			const TArray<uint8> Bytes = Save(Instance);

			SetAuthoredEuler(LocalRotation(Archetype), MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			const FVRotation& Rotation = LocalRotation(Loaded);
			TestTrue(TEXT("Own quaternion kept"), Rotation.Quaternion.Equals(QuatFromEuler(MakeLUFEulerDegrees(0.0, 90.0, 0.0)), 1e-9));
			TestTrue(TEXT("Inherited Euler ignored"), DisplaysEuler(Rotation, MakeLUFEulerDegrees(0.0, 90.0, 0.0)));
		});

		It(TEXT("keeps a quaternion-only write"), [this]()
		{
			SetAuthoredEuler(LocalRotation(Archetype), MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			FVRotation& Written = LocalRotation(Instance);
			Written.Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 90.0, 0.0));
			Written.AuthoredEulerDegrees.Reset();
			FOverridableManager::Get().OverrideProperty(Instance, WithChild(LocalRotationPath(), QuaternionProperty()));
			FOverridableManager::Get().OverrideProperty(Instance, WithChild(LocalRotationPath(), AuthoredEulerProperty()));
			const TArray<uint8> Bytes = Save(Instance);

			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			TestTrue(TEXT("Quaternion kept"), LocalRotation(Loaded).Quaternion.Equals(Written.Quaternion, 1e-9));
			TestTrue(TEXT("Shows the quaternion"), DisplaysEuler(LocalRotation(Loaded), MakeLUFEulerDegrees(0.0, 90.0, 0.0)));
		});

		It(TEXT("keeps a quaternion written after the Euler was authored"), [this]()
		{
			SetAuthoredEuler(LocalRotation(Archetype), MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			SetAuthoredEuler(LocalRotation(Instance), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			NotifyRotationEdited(Instance);
			const FQuat Rotated = QuatFromEuler(MakeLUFEulerDegrees(0.0, 90.0, 0.0));
			LocalRotation(Instance).Quaternion = Rotated;
			const TArray<uint8> Bytes = Save(Instance);

			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			TestTrue(TEXT("Quaternion kept"), LocalRotation(Loaded).Quaternion.Equals(Rotated, 1e-9));
			TestTrue(TEXT("Stale Euler ignored"), DisplaysEuler(LocalRotation(Loaded), MakeLUFEulerDegrees(0.0, 90.0, 0.0)));
		});

		It(TEXT("ignores an Euler-only override that no longer matches"), [this]()
		{
			SetAuthoredEuler(LocalRotation(Archetype), MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			SetAuthoredEuler(LocalRotation(Instance), MakeLUFEulerDegrees(0.0, 60.0, 0.0));
			FOverridableManager::Get().OverrideProperty(Instance, WithChild(LocalRotationPath(), AuthoredEulerProperty()));
			const TArray<uint8> Bytes = Save(Instance);

			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			const FVRotation& Rotation = LocalRotation(Loaded);
			TestTrue(TEXT("Quaternion kept"), Rotation.Quaternion.Equals(LocalRotation(Archetype).Quaternion, 1e-9));
			TestTrue(TEXT("Stale Euler ignored"), DisplaysEuler(Rotation, MakeLUFEulerDegrees(0.0, 30.0, 0.0)));
		});

		It(TEXT("keeps a quaternion override under a stale inherited Euler"), [this]()
		{
			SetAuthoredEuler(LocalRotation(Archetype), MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			const FQuat Rotated = QuatFromEuler(MakeLUFEulerDegrees(0.0, 90.0, 0.0));
			LocalRotation(Instance).Quaternion = Rotated;
			FOverridableManager::Get().OverrideProperty(Instance, WithChild(LocalRotationPath(), QuaternionProperty()));
			const TArray<uint8> Bytes = Save(Instance);

			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			TestTrue(TEXT("Quaternion kept"), LocalRotation(Loaded).Quaternion.Equals(Rotated, 1e-9));
			TestTrue(TEXT("Stale Euler ignored"), DisplaysEuler(LocalRotation(Loaded), MakeLUFEulerDegrees(0.0, 90.0, 0.0)));
		});

		It(TEXT("leaves legacy data untouched"), [this]()
		{
			LocalRotation(Archetype).Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 30.0, 0.0));
			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			const TArray<uint8> Bytes = Save(Instance);
			verse::transform_component* Loaded = MakeInstanceOf(Archetype);
			Load(Loaded, Bytes);
			TestFalse(TEXT("Euler unset"), LocalRotation(Loaded).AuthoredEulerDegrees.IsSet());
			TestFalse(TEXT("No rotation override"), IsOverridden(Loaded, LocalRotationPath()));
		});
	});

	Describe(TEXT("transform_component setters"), [this]()
	{
		It(TEXT("SetLocalFTransform keeps Euler when only translation changes"), [this]()
		{
			verse::transform_component* Component = NewObject<verse::transform_component>(Package, NAME_None, RF_Transactional);
			SetAuthoredEuler(LocalRotation(Component), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			FTransform Moved = Component->GetLocalFTransform();
			Moved.SetTranslation(FVector(100.0, 0.0, 0.0));
			Component->SetLocalFTransform(Moved);
			const FVRotation& Rotation = LocalRotation(Component);
			TestTrue(TEXT("Euler kept"), Rotation.AuthoredEulerDegrees.IsSet() && *Rotation.AuthoredEulerDegrees == MakeLUFEulerDegrees(0.0, 390.0, 0.0));
		});

		It(TEXT("SetLocalFTransform drops Euler when the rotation changes"), [this]()
		{
			verse::transform_component* Component = NewObject<verse::transform_component>(Package, NAME_None, RF_Transactional);
			SetAuthoredEuler(LocalRotation(Component), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			FTransform Rotated = Component->GetLocalFTransform();
			Rotated.SetRotation(FQuat(FVector::UpVector, 0.5));
			Component->SetLocalFTransform(Rotated);
			TestFalse(TEXT("Euler dropped"), LocalRotation(Component).AuthoredEulerDegrees.IsSet());
		});

		It(TEXT("SetGlobalFTransform keeps Euler when only translation changes"), [this]()
		{
			verse::transform_component* Component = NewObject<verse::transform_component>(Package, NAME_None, RF_Transactional);
			SetAuthoredEuler(LocalRotation(Component), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			FTransform Moved = Component->GetGlobalFTransform();
			Moved.SetRotation(Component->GetLocalFTransform().GetRotation());
			Moved.SetTranslation(FVector(0.0, 50.0, 0.0));
			Component->SetGlobalFTransform(Moved);
			const FVRotation& Rotation = LocalRotation(Component);
			TestTrue(TEXT("Euler kept"), Rotation.AuthoredEulerDegrees.IsSet() && *Rotation.AuthoredEulerDegrees == MakeLUFEulerDegrees(0.0, 390.0, 0.0));
		});
	});

	Describe(TEXT("Gizmo"), [this]()
	{
		It(TEXT("accumulates winding across rotation steps"), [this]()
		{
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphEntityInfo Created;
			RaisedErrors.CaptureErrorsIn([Subsystem, &Created]()
			{
				Created = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("AuthoredRotationGizmo"));
			});
			UBaseEntity* CreatedEntity = Created.Entity;
			ON_SCOPE_EXIT
			{
				if (CreatedEntity)
				{
					RaisedErrors.CaptureErrorsIn([Subsystem, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
				}
				TestEqual(TEXT("Raised errors"), RaisedErrors.GetErrors(), FString());
			};
			verse::entity* Entity = Cast<verse::entity>(CreatedEntity);
			verse::transform_component* Component = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
			if (!TestNotNull(TEXT("Transform component"), Component))
			{
				return;
			}

			FQuat LastWritten = FQuat::Identity;
			for (int32 Step = 1; Step <= 4; ++Step)
			{
				FTransform Local = Component->GetLocalFTransform();
				LastWritten = QuatFromEuler(MakeLUFEulerDegrees(0.0, FMath::UnwindDegrees(100.0 * Step), 0.0));
				Local.SetRotation(LastWritten);
				UE::SceneGraphAPI::SetLocalTransformOnComponent(Component, Local, ETransformElements::Rotation, /*bInteractive*/ true);
			}
			TestTrue(TEXT("Gizmo quaternion stored bit-identical"), FMemory::Memcmp(&LocalRotation(Component).Quaternion, &LastWritten, sizeof(FQuat)) == 0);
			const FVVector3 Display = GetDisplayEulerDegrees(LocalRotation(Component));
			TestTrue(TEXT("Up accumulated to 400"), FMath::IsNearlyEqual(Display.Up, 400.0, 1e-6));
		});

		It(TEXT("a stale Euler does not come back on the next rotation"), [this]()
		{
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphEntityInfo Created;
			RaisedErrors.CaptureErrorsIn([Subsystem, &Created]()
			{
				Created = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("AuthoredRotationGizmoStale"));
			});
			UBaseEntity* CreatedEntity = Created.Entity;
			ON_SCOPE_EXIT
			{
				if (CreatedEntity)
				{
					RaisedErrors.CaptureErrorsIn([Subsystem, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
				}
				TestEqual(TEXT("Raised errors"), RaisedErrors.GetErrors(), FString());
			};
			verse::entity* Entity = Cast<verse::entity>(CreatedEntity);
			verse::transform_component* Component = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
			if (!TestNotNull(TEXT("Transform component"), Component))
			{
				return;
			}

			// A quaternion-only writer leaves the authored 390 behind for an Up = 45 rotation
			SetAuthoredEuler(LocalRotation(Component), MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			LocalRotation(Component).Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 45.0, 0.0));

			FTransform Local = Component->GetLocalFTransform();
			Local.SetRotation(QuatFromEuler(MakeLUFEulerDegrees(0.0, 50.0, 0.0)));
			UE::SceneGraphAPI::SetLocalTransformOnComponent(Component, Local, ETransformElements::Rotation, /*bInteractive*/ true);
			TestTrue(TEXT("Up continues from the shown 45, not the stale 390"), DisplaysEuler(LocalRotation(Component), MakeLUFEulerDegrees(0.0, 50.0, 0.0)));
		});

		It(TEXT("a legacy rotation with Up beyond 90 keeps its displayed Left and Forward"), [this]()
		{
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphEntityInfo Created;
			RaisedErrors.CaptureErrorsIn([Subsystem, &Created]()
			{
				Created = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("AuthoredRotationGizmoLegacyUp120"));
			});
			UBaseEntity* CreatedEntity = Created.Entity;
			ON_SCOPE_EXIT
			{
				if (CreatedEntity)
				{
					RaisedErrors.CaptureErrorsIn([Subsystem, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
				}
				TestEqual(TEXT("Raised errors"), RaisedErrors.GetErrors(), FString());
			};
			verse::entity* Entity = Cast<verse::entity>(CreatedEntity);
			verse::transform_component* Component = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
			if (!TestNotNull(TEXT("Transform component"), Component))
			{
				return;
			}

			FVRotation& Rotation = LocalRotation(Component);
			Rotation.Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 120.0, 0.0));
			Rotation.AuthoredEulerDegrees.Reset();
			if (!TestTrue(TEXT("Legacy rotation shows (0, 120, 0)"), DisplaysEuler(Rotation, MakeLUFEulerDegrees(0.0, 120.0, 0.0))))
			{
				return;
			}

			FTransform Local = Component->GetLocalFTransform();
			Local.SetRotation(QuatFromEuler(MakeLUFEulerDegrees(0.0, 125.0, 0.0)));
			UE::SceneGraphAPI::SetLocalTransformOnComponent(Component, Local, ETransformElements::Rotation, /*bInteractive*/ true);
			TestTrue(TEXT("Shows (0, 125, 0), not (180, 55, 180)"), DisplaysEuler(LocalRotation(Component), MakeLUFEulerDegrees(0.0, 125.0, 0.0)));
		});

		It(TEXT("translation-only moves leave legacy rotation unauthored"), [this]()
		{
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphEntityInfo Parent;
			FSceneGraphEntityInfo Child;
			RaisedErrors.CaptureErrorsIn([Subsystem, &Parent, &Child]()
			{
				Parent = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("AuthoredRotationGizmoParent"));
				Subsystem->SetEntityTransform(Parent.Entity, FTransform(QuatFromEuler(MakeLUFEulerDegrees(13.0, 57.0, -71.0)), FVector(100.0, 200.0, 300.0)));
				Child = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform(FVector(150.0, 250.0, 350.0)), TEXT("AuthoredRotationGizmoChild"), Parent.Entity);
			});
			UBaseEntity* CreatedEntity = Parent.Entity;
			ON_SCOPE_EXIT
			{
				if (CreatedEntity)
				{
					RaisedErrors.CaptureErrorsIn([Subsystem, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
				}
				TestEqual(TEXT("Raised errors"), RaisedErrors.GetErrors(), FString());
			};
			verse::entity* ChildEntity = Cast<verse::entity>(Child.Entity);
			verse::transform_component* Component = ChildEntity ? ChildEntity->GetComponentByType<verse::transform_component>() : nullptr;
			if (!TestNotNull(TEXT("Child transform component"), Component))
			{
				return;
			}

			LocalRotation(Component).AuthoredEulerDegrees.Reset();
			FTransform Moved = Component->GetGlobalFTransform();
			Moved.AddToTranslation(FVector(10.0, 20.0, 30.0));
			UE::SceneGraphAPI::SetGlobalTransformOnComponent(Component, Moved, ETransformElements::All, /*bInteractive*/ true);
			TestFalse(TEXT("Euler stays unset"), LocalRotation(Component).AuthoredEulerDegrees.IsSet());
		});

		It(TEXT("translation-only moves keep authored Euler across quaternion noise"), [this]()
		{
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphEntityInfo Created;
			RaisedErrors.CaptureErrorsIn([Subsystem, &Created]()
			{
				Created = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("AuthoredRotationGizmoNoise"));
			});
			UBaseEntity* CreatedEntity = Created.Entity;
			ON_SCOPE_EXIT
			{
				if (CreatedEntity)
				{
					RaisedErrors.CaptureErrorsIn([Subsystem, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
				}
				TestEqual(TEXT("Raised errors"), RaisedErrors.GetErrors(), FString());
			};
			verse::entity* Entity = Cast<verse::entity>(CreatedEntity);
			verse::transform_component* Component = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
			if (!TestNotNull(TEXT("Transform component"), Component))
			{
				return;
			}

			const FVVector3 Euler = MakeLUFEulerDegrees(0.0, 390.0, 0.0);
			const FQuat EulerQuat = QuatFromEuler(Euler);
			FVRotation& Rotation = LocalRotation(Component);
			SetAuthoredEuler(Rotation, Euler);
			// The previous and new quats sit on either side of the Euler's match tolerance but within it of each other
			Rotation.Quaternion.X = EulerQuat.X + 0.9e-9;
			FQuat Noisy = EulerQuat;
			Noisy.X += 1.8e-9;
			if (!TestTrue(TEXT("Previous quaternion matches the Euler"), DoesEulerMatch(Euler, Rotation.Quaternion))
				|| !TestFalse(TEXT("Noisy quaternion misses the Euler"), DoesEulerMatch(Euler, Noisy))
				|| !TestTrue(TEXT("Noisy quaternion matches the previous one"), IsSameRotation(Noisy.GetNormalized(), Rotation.Quaternion.GetNormalized(), 1e-9)))
			{
				return;
			}

			FTransform Moved = Component->GetLocalFTransform();
			Moved.SetRotation(Noisy);
			Moved.AddToTranslation(FVector(10.0, 20.0, 30.0));
			UE::SceneGraphAPI::SetLocalTransformOnComponent(Component, Moved, ETransformElements::All, /*bInteractive*/ true);
			const FVRotation& Result = LocalRotation(Component);
			TestTrue(TEXT("Euler kept"), Result.AuthoredEulerDegrees.IsSet() && IsEqual(*Result.AuthoredEulerDegrees, Euler, 1e-6));
		});

		It(TEXT("rotation-only edits leave translation and scale without overrides"), [this]()
		{
			USceneGraphEditorSubsystem* Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
			UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors RaisedErrors;
			FSceneGraphEntityInfo Created;
			RaisedErrors.CaptureErrorsIn([Subsystem, &Created]()
			{
				Created = Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("AuthoredRotationGizmoRotationOnly"));
			});
			UBaseEntity* CreatedEntity = Created.Entity;
			ON_SCOPE_EXIT
			{
				if (CreatedEntity)
				{
					RaisedErrors.CaptureErrorsIn([Subsystem, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
				}
				TestEqual(TEXT("Raised errors"), RaisedErrors.GetErrors(), FString());
			};
			verse::entity* Entity = Cast<verse::entity>(CreatedEntity);
			verse::transform_component* Component = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
			if (!TestNotNull(TEXT("Transform component"), Component))
			{
				return;
			}
			FOverridableManager& Manager = FOverridableManager::Get();
			if (!TestTrue(TEXT("Overridable serialization enabled"), Manager.IsEnabled(Component)))
			{
				return;
			}

			const FPropertyVisitorPath TranslationPath = LocalTransformMemberPath(TEXT("Translation"));
			const FPropertyVisitorPath ScalePath = LocalTransformMemberPath(TEXT("Scale"));
			Manager.ClearOverriddenProperty(Component, LocalTransformPath());
			if (!TestFalse(TEXT("Translation starts without an override"), IsOverridden(Component, TranslationPath))
				|| !TestFalse(TEXT("Scale starts without an override"), IsOverridden(Component, ScalePath)))
			{
				return;
			}

			FTransform Local = Component->GetLocalFTransform();
			Local.SetRotation(QuatFromEuler(MakeLUFEulerDegrees(0.0, 45.0, 0.0)));
			UE::SceneGraphAPI::SetLocalTransformOnComponent(Component, Local, ETransformElements::Rotation, /*bInteractive*/ true);
			TestTrue(TEXT("Quaternion has its own override"), HasOwnOverride(Component, WithChild(LocalRotationPath(), QuaternionProperty())));
			TestTrue(TEXT("Euler has its own override"), HasOwnOverride(Component, WithChild(LocalRotationPath(), AuthoredEulerProperty())));
			TestFalse(TEXT("Translation not overridden"), IsOverridden(Component, TranslationPath));
			TestFalse(TEXT("Scale not overridden"), IsOverridden(Component, ScalePath));
		});
	});

	Describe(TEXT("Import"), [this]()
	{
		// Euler (10, 75, -40) paired with a quaternion from an Euler 5 degrees further in Up, which the Euler does not produce
		auto StaleRotation = []()
		{
			FVRotation Stale;
			SetAuthoredEuler(Stale, MakeLUFEulerDegrees(10.0, 75.0, -40.0));
			Stale.Quaternion = QuatFromEuler(MakeLUFEulerDegrees(10.0, 80.0, -40.0));
			return Stale;
		};

		auto RoundTripsThroughText = [this](const FVVector3& Euler)
		{
			FVRotation Source;
			SetAuthoredEuler(Source, Euler);
			FString Text;
			StaticStruct<FVRotation>()->ExportText(Text, &Source, nullptr, nullptr, PPF_None, nullptr);

			FVRotation Imported;
			const TCHAR* End = StaticStruct<FVRotation>()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, TEXT("FVRotation"));
			TestTrue(TEXT("Import succeeded"), End != nullptr);
			TestTrue(TEXT("Buffer consumed"), End != nullptr && *End == TEXT('\0'));
			TestTrue(*FString::Printf(TEXT("Euler (%g, %g, %g) kept exactly"), Euler.Left, Euler.Up, Euler.Forward),
				Imported.AuthoredEulerDegrees.IsSet() && *Imported.AuthoredEulerDegrees == Euler);
			TestTrue(*FString::Printf(TEXT("Quaternion for (%g, %g, %g) restored to full precision"), Euler.Left, Euler.Up, Euler.Forward),
				Imported.Quaternion.Equals(QuatFromEuler(Euler), 1e-9));
		};

		It(TEXT("FVRotation import keeps an Euler that produces the quaternion"), [RoundTripsThroughText]()
		{
			RoundTripsThroughText(MakeLUFEulerDegrees(10.0, 75.0, -40.0));
		});

		It(TEXT("FVRotation import keeps the Euler while Up sweeps 0 to 180"), [RoundTripsThroughText]()
		{
			for (int32 Up = 0; Up <= 180; Up += 10)
			{
				RoundTripsThroughText(MakeLUFEulerDegrees(10.0, Up, -40.0));
			}
		});

		It(TEXT("FVRotation import keeps the sign of a negated quaternion"), [this]()
		{
			FVRotation Source;
			SetAuthoredEuler(Source, MakeLUFEulerDegrees(10.0, 75.0, -40.0));
			Source.Quaternion = -Source.Quaternion;
			FString Text;
			StaticStruct<FVRotation>()->ExportText(Text, &Source, nullptr, nullptr, PPF_None, nullptr);

			FVRotation Imported;
			const TCHAR* End = StaticStruct<FVRotation>()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, TEXT("FVRotation"));
			TestTrue(TEXT("Import succeeded"), End != nullptr);
			TestTrue(TEXT("Euler kept"), Imported.AuthoredEulerDegrees.IsSet());
			TestTrue(TEXT("Quaternion keeps the imported sign"), Imported.Quaternion.Equals(Source.Quaternion, 1e-9));
		});

		It(TEXT("FVRotation import drops an Euler that does not produce the quaternion"), [this, StaleRotation]()
		{
			const FVRotation Stale = StaleRotation();
			FString Text;
			StaticStruct<FVRotation>()->ExportText(Text, &Stale, nullptr, nullptr, PPF_None, nullptr);
			TestTrue(TEXT("Text carries the stale Euler"), Text.Contains(TEXT("AuthoredEulerDegrees")));

			FVRotation Imported;
			const TCHAR* End = StaticStruct<FVRotation>()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, TEXT("FVRotation"));
			TestTrue(TEXT("Import succeeded"), End != nullptr);
			TestFalse(TEXT("Euler dropped"), Imported.AuthoredEulerDegrees.IsSet());
			TestTrue(TEXT("Quaternion as written"), Imported.Quaternion.Equals(Stale.Quaternion, 1e-6));
		});

		It(TEXT("FVRotation import keeps a one millidegree quaternion-only edit"), [this]()
		{
			FVRotation Edited;
			SetAuthoredEuler(Edited, MakeLUFEulerDegrees(0.0, 390.0, 0.0));
			Edited.Quaternion = QuatFromEuler(MakeLUFEulerDegrees(0.0, 30.001, 0.0));
			FString Text;
			StaticStruct<FVRotation>()->ExportText(Text, &Edited, nullptr, nullptr, PPF_None, nullptr);

			FVRotation Imported;
			const TCHAR* End = StaticStruct<FVRotation>()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, TEXT("FVRotation"));
			TestTrue(TEXT("Import succeeded"), End != nullptr);
			TestFalse(TEXT("Stale Euler dropped"), Imported.AuthoredEulerDegrees.IsSet());
			TestTrue(TEXT("Quaternion as written"), Imported.Quaternion.Equals(Edited.Quaternion, 1e-6));
		});

		It(TEXT("FVTransform import reconciles the nested rotation"), [this, StaleRotation]()
		{
			FVTransform Stale;
			Stale.Rotation = StaleRotation();
			FString Text;
			StaticStruct<FVTransform>()->ExportText(Text, &Stale, nullptr, nullptr, PPF_None, nullptr);

			FVTransform Imported;
			const TCHAR* End = StaticStruct<FVTransform>()->ImportText(*Text, &Imported, nullptr, PPF_None, nullptr, TEXT("FVTransform"));
			TestTrue(TEXT("Import succeeded"), End != nullptr);
			TestFalse(TEXT("Euler dropped"), Imported.Rotation.AuthoredEulerDegrees.IsSet());
			TestTrue(TEXT("Quaternion as written"), Imported.Rotation.Quaternion.Equals(Stale.Rotation.Quaternion, 1e-6));
		});

		It(TEXT("transform_component property import drops a stale Euler"), [this, StaleRotation]()
		{
			verse::transform_component* Source = MakeInstanceOf(Archetype);
			LocalRotation(Source) = StaleRotation();
			FString Text;
			LocalTransformProperty()->ExportText_InContainer(0, Text, Source, nullptr, nullptr, PPF_None);

			verse::transform_component* Instance = MakeInstanceOf(Archetype);
			LocalTransformProperty()->ImportText_InContainer(*Text, Instance, Instance, PPF_None);
			TestFalse(TEXT("Euler dropped"), LocalRotation(Instance).AuthoredEulerDegrees.IsSet());
			TestTrue(TEXT("Quaternion as written"), LocalRotation(Instance).Quaternion.Equals(StaleRotation().Quaternion, 1e-6));
		});
	});
}

#endif
