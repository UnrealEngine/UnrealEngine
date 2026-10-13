// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "BindableValue/UAFBindableTypes.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigRuntimeAsset.h"
#include "Misc/ScopeExit.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyDefines.h"
#include "RigVMCore/RigVM.h"
#include "RigVMCore/RigVMPropertyBag.h"
#include "RigVMTypeUtils.h"
#include "StructUtils/PropertyBag.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFControlRigNode.h"
#include "UAFAssetInstance.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

// A unity build merges this suite's test files into one translation unit, where an anonymous namespace
// does not keep names apart. This file's own namespace keeps its helpers apart from those of the sibling files.
namespace UE::UAF::AnimNode::Tests::ControlRigNode
{
	namespace
	{
		const FName SpeedName(TEXT("Speed"));
		const FName OffsetName(TEXT("Offset"));
		const FName ModeName(TEXT("Mode"));
		const FName TintName(TEXT("Tint"));
		const FName TargetName(TEXT("Target"));
		const FName HiddenName(TEXT("Hidden"));
		const FName AddedName(TEXT("Added"));

		// Returns a reflected member that C++ access rules hide from this test
		template<typename TValue>
		TValue& GetReflectedMember(const UStruct& Struct, void* Container, const FName MemberName)
		{
			const FProperty* Property = Struct.FindPropertyByName(MemberName);
			checkf(Property != nullptr, TEXT("%s has no reflected member %s"), *Struct.GetName(), *MemberName.ToString());
			return *Property->ContainerPtrToValuePtr<TValue>(Container);
		}

		FInstancedPropertyBag& GetInputBindings(FUAFControlRigDesc& Desc)
		{
			return GetReflectedMember<FInstancedPropertyBag>(*FUAFControlRigDesc::StaticStruct(), &Desc, TEXT("InputBindings"));
		}

		FInstancedPropertyBag& GetInputDefaults(FUAFControlRigDesc& Desc)
		{
			return GetReflectedMember<FInstancedPropertyBag>(*FUAFControlRigDesc::StaticStruct(), &Desc, TEXT("InputDefaults"));
		}

		TArray<FName>& GetExposedVariableNames(FUAFControlRigDesc& Desc)
		{
			return GetReflectedMember<TArray<FName>>(*FUAFControlRigDesc::StaticStruct(), &Desc, TEXT("ExposedPropertyVariableNames"));
		}

		// Returns the bindable struct a refresh chose for a variable, or null when it made no binding
		const UObject* GetBindingType(const FInstancedPropertyBag& Bindings, const FName Name)
		{
			const FPropertyBagPropertyDesc* PropertyDesc = Bindings.FindPropertyDescByName(Name);
			return PropertyDesc != nullptr ? PropertyDesc->ValueTypeObject.Get() : nullptr;
		}

		template<typename TBinding>
		TBinding* FindBinding(const FInstancedPropertyBag& Bindings, const FName Name)
		{
			TValueOrError<TBinding*, EPropertyBagResult> Result = Bindings.GetValueStruct<TBinding>(Name);
			return Result.HasValue() ? Result.GetValue() : nullptr;
		}

		// Describes a rig variable. Without CPF_DisableEditOnInstance, a variable reads back as public and writable
		FRigVMPropertyDescription MakeVariable(const FName Name, const FString& CPPType, UObject* CPPTypeObject = nullptr, const bool bIsPublic = true)
		{
			EPropertyFlags PropertyFlags = CPF_Edit | CPF_BlueprintVisible;
			if (!bIsPublic)
			{
				PropertyFlags |= CPF_DisableEditOnInstance;
			}

			return FRigVMPropertyDescription(Name, CPPType, CPPTypeObject, FString(), PropertyFlags, TMap<FName, FString>());
		}

		/**
		 * Creates a Control Rig asset that has the given variables and no graph.
		 *
		 * The variable API of URigVMRuntimeAsset is protected, so this fills the Variables bag through
		 * reflection. GetExternalVariables reads only that bag.
		 */
		TStrongObjectPtr<UControlRigRuntimeAsset> MakeRigAsset(const TArray<FRigVMPropertyDescription>& Variables)
		{
			UControlRigRuntimeAsset* Asset = NewObject<UControlRigRuntimeAsset>(GetTransientPackage(), NAME_None, RF_Transient);

			// The asset factory gets the VM from Initialize, which also creates an editor asset that these
			// tests do not need. Instancing a rig needs the VM, and copies the hierarchy into the instance
			GetReflectedMember<TObjectPtr<URigVM>>(*URigVMRuntimeAsset::StaticClass(), Asset, TEXT("VM")) = NewObject<URigVM>(Asset);
			Asset->SetHierarchy(NewObject<URigHierarchy>(Asset));

			GetReflectedMember<FRigVMPropertyBag>(*URigVMRuntimeAsset::StaticClass(), Asset, TEXT("Variables")).AddProperties(Variables);

			return TStrongObjectPtr<UControlRigRuntimeAsset>(Asset);
		}

		FControlRigAssetStrongReference MakeReference(const TStrongObjectPtr<UControlRigRuntimeAsset>& Asset)
		{
			return FControlRigAssetStrongReference(TObjectPtr<UControlRigRuntimeAsset>(Asset.Get()));
		}

		UControlRig* FindControlRigOuteredTo(UObject* HostObject)
		{
			TArray<UObject*> Inner;
			GetObjectsWithOuter(HostObject, Inner, EGetObjectsFlags::None);

			for (UObject* Object : Inner)
			{
				if (UControlRig* ControlRig = Cast<UControlRig>(Object))
				{
					return ControlRig;
				}
			}

			return nullptr;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_RefreshBindsEachPublicVariable, "Animation.UAF.AnimNode.ControlRig.Refresh.BindsEachPublicVariable", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A refresh must give every public variable a binding of the matching bindable type, and a default
	// value of the variable's own type. A private variable must get neither.
	bool FControlRigNode_RefreshBindsEachPublicVariable::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(SpeedName, RigVMTypeUtils::FloatType),
			MakeVariable(OffsetName, RigVMTypeUtils::GetUniqueStructTypeName(TBaseStructure<FVector>::Get()), TBaseStructure<FVector>::Get()),
			MakeVariable(ModeName, RigVMTypeUtils::CPPTypeFromEnum(StaticEnum<ERigControlType>()), StaticEnum<ERigControlType>()),
			MakeVariable(TintName, RigVMTypeUtils::GetUniqueStructTypeName(TBaseStructure<FLinearColor>::Get()), TBaseStructure<FLinearColor>::Get()),
			MakeVariable(TargetName, RigVMTypeUtils::CPPTypeFromObject(UObject::StaticClass()), UObject::StaticClass()),
			MakeVariable(HiddenName, RigVMTypeUtils::FloatType, nullptr, /*bIsPublic*/ false),
		});

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));

		const FInstancedPropertyBag& Bindings = GetInputBindings(Desc);
		TestTrue(TEXT("A float variable gets a float binding"), GetBindingType(Bindings, SpeedName) == FBindableFloat::StaticStruct());
		TestTrue(TEXT("A vector variable gets a vector binding"), GetBindingType(Bindings, OffsetName) == FBindableVector::StaticStruct());
		TestTrue(TEXT("An enum variable gets an enum binding"), GetBindingType(Bindings, ModeName) == FBindableEnum::StaticStruct());
		TestTrue(TEXT("A struct variable with no dedicated binding gets a struct binding"), GetBindingType(Bindings, TintName) == FBindableStruct::StaticStruct());
		TestTrue(TEXT("An object variable gets an object binding"), GetBindingType(Bindings, TargetName) == FBindableObject::StaticStruct());
		TestTrue(TEXT("A private variable gets no binding"), GetBindingType(Bindings, HiddenName) == nullptr);

		const FInstancedPropertyBag& Defaults = GetInputDefaults(Desc);
		const FPropertyBagPropertyDesc* SpeedDefault = Defaults.FindPropertyDescByName(SpeedName);
		const FPropertyBagPropertyDesc* OffsetDefault = Defaults.FindPropertyDescByName(OffsetName);
		const FPropertyBagPropertyDesc* ModeDefault = Defaults.FindPropertyDescByName(ModeName);
		const FPropertyBagPropertyDesc* TintDefault = Defaults.FindPropertyDescByName(TintName);
		const FPropertyBagPropertyDesc* TargetDefault = Defaults.FindPropertyDescByName(TargetName);
		TestTrue(TEXT("The float default is a float"), SpeedDefault != nullptr && SpeedDefault->ValueType == EPropertyBagPropertyType::Float);
		TestTrue(TEXT("The vector default is an FVector"), OffsetDefault != nullptr && OffsetDefault->ValueTypeObject == TBaseStructure<FVector>::Get());
		TestTrue(TEXT("The enum default has the variable's enum"), ModeDefault != nullptr && ModeDefault->ValueTypeObject == StaticEnum<ERigControlType>());
		TestTrue(TEXT("The struct default has the variable's struct"), TintDefault != nullptr && TintDefault->ValueTypeObject == TBaseStructure<FLinearColor>::Get());
		TestTrue(TEXT("The object default has the variable's class"), TargetDefault != nullptr && TargetDefault->ValueTypeObject == UObject::StaticClass());
		TestTrue(TEXT("A private variable gets no default"), Defaults.FindPropertyDescByName(HiddenName) == nullptr);

		const FBindableEnum* ModeBinding = FindBinding<FBindableEnum>(Bindings, ModeName);
		TestTrue(TEXT("The enum binding knows the variable's enum"), ModeBinding != nullptr && ModeBinding->GetEnumClass() == StaticEnum<ERigControlType>());

		TestTrue(TEXT("A fresh binding overrides nothing, so no variable is exposed"), GetExposedVariableNames(Desc).IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_RefreshExposesAChangedConstant, "Animation.UAF.AnimNode.ControlRig.Refresh.ExposesAChangedConstant", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A binding whose constant differs from the default overrides the rig's own variable mapping, so a
	// refresh must expose it. The refresh must also keep the constant the user authored.
	bool FControlRigNode_RefreshExposesAChangedConstant::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(SpeedName, RigVMTypeUtils::FloatType),
			MakeVariable(ModeName, RigVMTypeUtils::CPPTypeFromEnum(StaticEnum<ERigControlType>()), StaticEnum<ERigControlType>()),
		});

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));

		FBindableFloat* SpeedBinding = FindBinding<FBindableFloat>(GetInputBindings(Desc), SpeedName);
		if (!TestNotNull(TEXT("The float variable has a binding"), SpeedBinding))
		{
			return false;
		}

		SpeedBinding->SetConstantValue(5.0f);
		Desc.Refresh();

		TestTrue(TEXT("A changed float constant exposes its variable"), GetExposedVariableNames(Desc).Contains(SpeedName));
		TestFalse(TEXT("An unchanged enum constant does not expose its variable"), GetExposedVariableNames(Desc).Contains(ModeName));

		FBindableEnum* ModeBinding = FindBinding<FBindableEnum>(GetInputBindings(Desc), ModeName);
		if (!TestNotNull(TEXT("The enum variable has a binding"), ModeBinding))
		{
			return false;
		}

		ModeBinding->SetConstantValue(ERigControlType::Transform);
		Desc.Refresh();

		TestTrue(TEXT("A changed enum constant exposes its variable"), GetExposedVariableNames(Desc).Contains(ModeName));

		const FBindableFloat* RefreshedSpeedBinding = FindBinding<FBindableFloat>(GetInputBindings(Desc), SpeedName);
		TestTrue(TEXT("A refresh keeps the authored constant"), RefreshedSpeedBinding != nullptr && RefreshedSpeedBinding->GetConstantValue() == 5.0f);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_RefreshWaitsForTheRigToLoad, "Animation.UAF.AnimNode.ControlRig.Refresh.WaitsForTheRigToLoad", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A descriptor that loads before its rig cannot read the rig, so it must defer the refresh until the
	// rig has loaded. A copy made in the meantime must carry the pending refresh with it.
	bool FControlRigNode_RefreshWaitsForTheRigToLoad::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(SpeedName, RigVMTypeUtils::FloatType),
		});

		// Make the rig look like it is still loading
		Asset->SetFlags(RF_NeedPostLoad);
		ON_SCOPE_EXIT
		{
			Asset->ClearFlags(RF_NeedPostLoad);
		};

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));
		TestTrue(TEXT("A rig that is still loading gives no binding"), GetBindingType(GetInputBindings(Desc), SpeedName) == nullptr);

		FUAFControlRigDesc Copy = Desc;

		Desc.ConditionalRefresh();
		TestTrue(TEXT("A conditional refresh cannot run while the rig is still loading"), GetBindingType(GetInputBindings(Desc), SpeedName) == nullptr);

		Asset->ClearFlags(RF_NeedPostLoad);

		Desc.ConditionalRefresh();
		TestTrue(TEXT("The pending refresh runs once the rig has loaded"), GetBindingType(GetInputBindings(Desc), SpeedName) == FBindableFloat::StaticStruct());

		Copy.ConditionalRefresh();
		TestTrue(TEXT("A copy carries the pending refresh"), GetBindingType(GetInputBindings(Copy), SpeedName) == FBindableFloat::StaticStruct());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_UpdateWritesABoundConstantIntoTheRig, "Animation.UAF.AnimNode.ControlRig.Update.WritesABoundConstantIntoTheRig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// The first update evaluates every binding, and an exposed binding must then reach the rig variable
	// it overrides. This covers the path from the descriptor's bindings to the rig instance.
	bool FControlRigNode_UpdateWritesABoundConstantIntoTheRig::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(SpeedName, RigVMTypeUtils::FloatType),
		});

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));

		FBindableFloat* SpeedBinding = FindBinding<FBindableFloat>(GetInputBindings(Desc), SpeedName);
		if (!TestNotNull(TEXT("The float variable has a binding"), SpeedBinding))
		{
			return false;
		}

		constexpr float BoundSpeed = 5.0f;
		SpeedBinding->SetConstantValue(BoundSpeed);
		Desc.Refresh();

		if (!TestTrue(TEXT("The changed constant exposes the variable"), GetExposedVariableNames(Desc).Contains(SpeedName)))
		{
			return false;
		}

		// A unique package per run. A rig from an earlier run stays outered to its package until GC, and
		// FindControlRigOuteredTo could return that rig
		const FName HostPackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/UAFControlRigNodeTest_WritesABoundConstant"));
		TStrongObjectPtr<UPackage> HostObject(CreatePackage(*HostPackageName.ToString()));
		FUAFAssetInstance AssetInstance;
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;

		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);

			Node = Desc.CreateInstance(Context);
			UControlRig* ControlRig = FindControlRigOuteredTo(HostObject.Get());
			if (TestNotNull(TEXT("The node creates a rig instance"), ControlRig))
			{
				static_cast<FUAFControlRig*>(Node.GetReference())->PreUpdate(Context);

				const FRigVMExternalVariable SpeedVariable = ControlRig->GetPublicVariableByName(SpeedName);
				if (TestTrue(TEXT("The rig instance has the variable"), SpeedVariable.IsValid() && SpeedVariable.GetMemory() != nullptr))
				{
					TestEqual(TEXT("The update writes the bound constant into the rig"), *reinterpret_cast<const float*>(SpeedVariable.GetMemory()), BoundSpeed);
				}
			}
		}

		// A node must be destroyed inside a live update context
		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
			Node = nullptr;
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_UpdateFollowsARigCompile, "Animation.UAF.AnimNode.ControlRig.Update.FollowsARigCompile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A compile that adds a variable to a rig asset replaces the variable storage of every rig instance in
	// place, without reinstancing, and frees the old storage. The next update must write the bound values
	// into the new storage. It wrote through pointers into the freed storage instead, which crashed the
	// editor when a rig was compiled during PIE (UE-400792).
	bool FControlRigNode_UpdateFollowsARigCompile::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(SpeedName, RigVMTypeUtils::FloatType),
			MakeVariable(OffsetName, RigVMTypeUtils::GetUniqueStructTypeName(TBaseStructure<FVector>::Get()), TBaseStructure<FVector>::Get()),
			MakeVariable(ModeName, RigVMTypeUtils::CPPTypeFromEnum(StaticEnum<ERigControlType>()), StaticEnum<ERigControlType>()),
		});

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));

		FBindableFloat* SpeedBinding = FindBinding<FBindableFloat>(GetInputBindings(Desc), SpeedName);
		FBindableVector* OffsetBinding = FindBinding<FBindableVector>(GetInputBindings(Desc), OffsetName);
		FBindableEnum* ModeBinding = FindBinding<FBindableEnum>(GetInputBindings(Desc), ModeName);
		if (!TestNotNull(TEXT("The float variable has a binding"), SpeedBinding)
			|| !TestNotNull(TEXT("The vector variable has a binding"), OffsetBinding)
			|| !TestNotNull(TEXT("The enum variable has a binding"), ModeBinding))
		{
			return false;
		}

		// The vector takes the struct path, which is where the crash happened. The enum checks that the
		// node's cached property counts as the same type as the rig variable, which the node requires
		constexpr float BoundSpeed = 5.0f;
		const FVector BoundOffset(1.0, 2.0, 3.0);
		constexpr ERigControlType BoundMode = ERigControlType::Transform;
		SpeedBinding->SetConstantValue(BoundSpeed);
		OffsetBinding->SetConstantValue(BoundOffset);
		ModeBinding->SetConstantValue(BoundMode);
		Desc.Refresh();

		const TArray<FName>& ExposedNames = GetExposedVariableNames(Desc);
		if (!TestTrue(TEXT("The changed constants expose every variable"), ExposedNames.Contains(SpeedName) && ExposedNames.Contains(OffsetName) && ExposedNames.Contains(ModeName)))
		{
			return false;
		}

		const FName HostPackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/UAFControlRigNodeTest_FollowsARigCompile"));
		TStrongObjectPtr<UPackage> HostObject(CreatePackage(*HostPackageName.ToString()));
		FUAFAssetInstance AssetInstance;
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;

		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);

			Node = Desc.CreateInstance(Context);

			const TStrongObjectPtr<UControlRig> ControlRig(FindControlRigOuteredTo(HostObject.Get()));
			if (TestTrue(TEXT("The node creates a rig instance"), ControlRig.IsValid()))
			{
				FUAFControlRig* ControlRigNode = static_cast<FUAFControlRig*>(Node.GetReference());
				ControlRigNode->PreUpdate(Context);

				// Do what a compile through the rig editor does to the asset and to its instances. The instance
				// frees its old storage when it takes the new one
				GetReflectedMember<FRigVMPropertyBag>(*URigVMRuntimeAsset::StaticClass(), Asset.Get(), TEXT("Variables")).AddProperties({ MakeVariable(AddedName, RigVMTypeUtils::FloatType) });
				ControlRig->CopyExternalVariableDefaultValuesFromCDO();

				ControlRigNode->PreUpdate(Context);

				const FRigVMExternalVariable SpeedVariable = ControlRig->GetPublicVariableByName(SpeedName);
				if (TestTrue(TEXT("The compiled rig still has the float variable"), SpeedVariable.IsValid() && SpeedVariable.GetMemory() != nullptr))
				{
					TestEqual(TEXT("The update writes the bound float into the new storage"), *reinterpret_cast<const float*>(SpeedVariable.GetMemory()), BoundSpeed);
				}

				const FRigVMExternalVariable OffsetVariable = ControlRig->GetPublicVariableByName(OffsetName);
				if (TestTrue(TEXT("The compiled rig still has the vector variable"), OffsetVariable.IsValid() && OffsetVariable.GetMemory() != nullptr))
				{
					TestEqual(TEXT("The update writes the bound vector into the new storage"), *reinterpret_cast<const FVector*>(OffsetVariable.GetMemory()), BoundOffset);
				}

				const FRigVMExternalVariable ModeVariable = ControlRig->GetPublicVariableByName(ModeName);
				if (TestTrue(TEXT("The compiled rig still has the enum variable"), ModeVariable.IsValid() && ModeVariable.GetMemory() != nullptr))
				{
					TestTrue(TEXT("The update writes the bound enum into the new storage"), *reinterpret_cast<const ERigControlType*>(ModeVariable.GetMemory()) == BoundMode);
				}
			}
		}

		// A node must be destroyed inside a live update context
		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
			Node = nullptr;
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_UpdateSkipsAVariableWhoseTypeChanged, "Animation.UAF.AnimNode.ControlRig.Update.SkipsAVariableWhoseTypeChanged", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A compile can change the type of an exposed variable before the descriptor refreshes. The node's
	// cached value then has the old type, and copying it into the new, smaller variable writes past the
	// variable. The update must leave that variable alone until the descriptor catches up.
	bool FControlRigNode_UpdateSkipsAVariableWhoseTypeChanged::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(OffsetName, RigVMTypeUtils::GetUniqueStructTypeName(TBaseStructure<FVector>::Get()), TBaseStructure<FVector>::Get()),
		});

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));

		FBindableVector* OffsetBinding = FindBinding<FBindableVector>(GetInputBindings(Desc), OffsetName);
		if (!TestNotNull(TEXT("The vector variable has a binding"), OffsetBinding))
		{
			return false;
		}

		OffsetBinding->SetConstantValue(FVector(1.0, 2.0, 3.0));
		Desc.Refresh();

		if (!TestTrue(TEXT("The changed constant exposes the variable"), GetExposedVariableNames(Desc).Contains(OffsetName)))
		{
			return false;
		}

		const FName HostPackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/UAFControlRigNodeTest_SkipsAVariableWhoseTypeChanged"));
		TStrongObjectPtr<UPackage> HostObject(CreatePackage(*HostPackageName.ToString()));
		FUAFAssetInstance AssetInstance;
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;

		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);

			Node = Desc.CreateInstance(Context);

			const TStrongObjectPtr<UControlRig> ControlRig(FindControlRigOuteredTo(HostObject.Get()));
			if (TestTrue(TEXT("The node creates a rig instance"), ControlRig.IsValid()))
			{
				FUAFControlRig* ControlRigNode = static_cast<FUAFControlRig*>(Node.GetReference());
				ControlRigNode->PreUpdate(Context);

				// Compile the asset with the variable changed to a smaller struct. The descriptor is not refreshed
				FRigVMPropertyBag& AssetVariables = GetReflectedMember<FRigVMPropertyBag>(*URigVMRuntimeAsset::StaticClass(), Asset.Get(), TEXT("Variables"));
				AssetVariables.RemovePropertyByName(OffsetName);
				AssetVariables.AddProperties({ MakeVariable(OffsetName, RigVMTypeUtils::GetUniqueStructTypeName(TBaseStructure<FVector2D>::Get()), TBaseStructure<FVector2D>::Get()) });
				ControlRig->CopyExternalVariableDefaultValuesFromCDO();

				ControlRigNode->PreUpdate(Context);

				const FRigVMExternalVariable OffsetVariable = ControlRig->GetPublicVariableByName(OffsetName);
				if (TestTrue(TEXT("The compiled rig has the retyped variable"), OffsetVariable.IsValid() && OffsetVariable.GetMemory() != nullptr && OffsetVariable.GetCPPTypeObject() == TBaseStructure<FVector2D>::Get()))
				{
					TestEqual(TEXT("The update does not copy the old type into the retyped variable"), *reinterpret_cast<const FVector2D*>(OffsetVariable.GetMemory()), FVector2D::ZeroVector);
				}
			}
		}

		// A node must be destroyed inside a live update context
		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
			Node = nullptr;
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FControlRigNode_UpdateSkipsAVariableTheRigRemoved, "Animation.UAF.AnimNode.ControlRig.Update.SkipsAVariableTheRigRemoved", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A compile can remove an exposed variable before the descriptor refreshes. The update must skip that
	// variable and still write the others into the new storage.
	bool FControlRigNode_UpdateSkipsAVariableTheRigRemoved::RunTest(const FString& InParameters)
	{
		const TStrongObjectPtr<UControlRigRuntimeAsset> Asset = MakeRigAsset(
		{
			MakeVariable(SpeedName, RigVMTypeUtils::FloatType),
			MakeVariable(OffsetName, RigVMTypeUtils::GetUniqueStructTypeName(TBaseStructure<FVector>::Get()), TBaseStructure<FVector>::Get()),
		});

		FUAFControlRigDesc Desc;
		Desc.SetControlRigReference(MakeReference(Asset));

		FBindableFloat* SpeedBinding = FindBinding<FBindableFloat>(GetInputBindings(Desc), SpeedName);
		FBindableVector* OffsetBinding = FindBinding<FBindableVector>(GetInputBindings(Desc), OffsetName);
		if (!TestNotNull(TEXT("The float variable has a binding"), SpeedBinding) || !TestNotNull(TEXT("The vector variable has a binding"), OffsetBinding))
		{
			return false;
		}

		constexpr float BoundSpeed = 5.0f;
		SpeedBinding->SetConstantValue(BoundSpeed);
		OffsetBinding->SetConstantValue(FVector(1.0, 2.0, 3.0));
		Desc.Refresh();

		if (!TestTrue(TEXT("The changed constants expose both variables"), GetExposedVariableNames(Desc).Contains(SpeedName) && GetExposedVariableNames(Desc).Contains(OffsetName)))
		{
			return false;
		}

		const FName HostPackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/UAFControlRigNodeTest_SkipsAVariableTheRigRemoved"));
		TStrongObjectPtr<UPackage> HostObject(CreatePackage(*HostPackageName.ToString()));
		FUAFAssetInstance AssetInstance;
		FUAFAnimNodeReferenceCollector GCReferences;
		FUAFAnimNodePtr Node;

		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);

			Node = Desc.CreateInstance(Context);

			const TStrongObjectPtr<UControlRig> ControlRig(FindControlRigOuteredTo(HostObject.Get()));
			if (TestTrue(TEXT("The node creates a rig instance"), ControlRig.IsValid()))
			{
				FUAFControlRig* ControlRigNode = static_cast<FUAFControlRig*>(Node.GetReference());
				ControlRigNode->PreUpdate(Context);

				// Compile the asset without the vector variable. The descriptor is not refreshed
				GetReflectedMember<FRigVMPropertyBag>(*URigVMRuntimeAsset::StaticClass(), Asset.Get(), TEXT("Variables")).RemovePropertyByName(OffsetName);
				ControlRig->CopyExternalVariableDefaultValuesFromCDO();

				ControlRigNode->PreUpdate(Context);

				TestFalse(TEXT("The compiled rig no longer has the vector variable"), ControlRig->GetPublicVariableByName(OffsetName).IsValid());

				const FRigVMExternalVariable SpeedVariable = ControlRig->GetPublicVariableByName(SpeedName);
				if (TestTrue(TEXT("The compiled rig still has the float variable"), SpeedVariable.IsValid() && SpeedVariable.GetMemory() != nullptr))
				{
					TestEqual(TEXT("The update still writes the remaining bound float"), *reinterpret_cast<const float*>(SpeedVariable.GetMemory()), BoundSpeed);
				}
			}
		}

		// A node must be destroyed inside a live update context
		{
			FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
			Node = nullptr;
		}

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
