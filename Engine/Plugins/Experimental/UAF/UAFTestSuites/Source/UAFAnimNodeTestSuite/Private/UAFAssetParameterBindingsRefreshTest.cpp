// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimNextRigVMAsset.h"
#include "AnimNode/UAFAnimTreeController.h"
#include "AnimNode/UAFAnimTreeEdGraphNode.h"
#include "AnimNode/UAFAnimTreeGraphUtils.h"
#include "AnimNode/UAFAnimTreeLibrary.h"
#include "BindableValue/UAFBindableTypes.h"
#include "BindableValue/UAFBindableUtils.h"
#include "BindableValue/UAFPropertyBinding.h"
#include "DetailWidgetRow.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/EngineTypes.h"
#include "IDetailPropertyRow.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Modules/ModuleManager.h"
#include "Param/ParamType.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFAnimTree.h"
#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasParameterBindings.h"
#include "UAF/AnimNodes/UAFAnimTreeNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "UAFAnimTreeTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "Variables/AnimNextSharedVariables.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Tests
{
	// Friend of UUAFRigVMAsset that authors compiled variable data by hand, in place of the editor compiler.
	// The runtime half of these tests is in the UAFAnimNode low-level tests, which build without WITH_EDITOR and so cannot call Refresh.
	// Those tests have their own fixture, FAssetParameterBindingsTestFixture, in another binary.
	struct FAssetParameterBindingsRefreshTestFixture
	{
		struct FVariable
		{
			FName Name;
			EPropertyBagPropertyType Type;
			EUAFVariableScope Scope;
			const UObject* TypeObject = nullptr;
		};

		template<typename AssetType = UUAFSharedVariables>
		static AssetType* CreateAsset(TConstArrayView<FVariable> InVariables)
		{
			AssetType* Asset = NewObject<AssetType>(GetTransientPackage(), NAME_None, RF_Transient);

			TArray<FPropertyBagPropertyDesc> Descs;
			for (const FVariable& Variable : InVariables)
			{
				Descs.Emplace(Variable.Name, Variable.Type, Variable.TypeObject);
				Asset->VariableScopes.Add(Variable.Name, Variable.Scope);
			}
			Asset->VariableDefaults.AddProperties(Descs);
			Asset->RebuildVariableNameIndex();

			return Asset;
		}

		static FInstancedPropertyBag& GetVariableDefaults(UUAFRigVMAsset& InAsset)
		{
			return InAsset.VariableDefaults;
		}

		static void SetScope(UUAFRigVMAsset& InAsset, FName InName, EUAFVariableScope InScope)
		{
			InAsset.VariableScopes.FindOrAdd(InName) = InScope;
		}
	};
}

namespace UE::UAF::AnimNode::Tests
{
	namespace ParameterBindingsRefresh
	{
		using FFixture = UE::UAF::Tests::FAssetParameterBindingsRefreshTestFixture;

		// A Speed (float) and Count (int32) parameter, plus an Internal variable that must not be exposed.
		template<typename AssetType = UUAFSharedVariables>
		static AssetType* CreateParameterAsset()
		{
			AssetType* Asset = FFixture::CreateAsset<AssetType>(
				{
					{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
					{ TEXT("Count"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Parameter },
					{ TEXT("Hidden"), EPropertyBagPropertyType::Float, EUAFVariableScope::Internal },
				});

			FInstancedPropertyBag& Defaults = FFixture::GetVariableDefaults(*Asset);
			Defaults.SetValueFloat(TEXT("Speed"), 1.0f);
			Defaults.SetValueInt32(TEXT("Count"), 3);
			Defaults.SetValueFloat(TEXT("Hidden"), 2.0f);
			return Asset;
		}

		// An asset with one enum Parameter named Mode, of type InEnum, whose default is InDefault.
		static UUAFSharedVariables* CreateEnumParameterAsset(const UEnum* InEnum, int64 InDefault)
		{
			UUAFSharedVariables* Asset = FFixture::CreateAsset({ { TEXT("Mode"), EPropertyBagPropertyType::Enum, EUAFVariableScope::Parameter, InEnum } });
			FFixture::GetVariableDefaults(*Asset).SetValueEnum(TEXT("Mode"), InDefault, InEnum);
			return Asset;
		}

		// Returns the bindable of entry InName, or null after reporting a test failure.
		template<typename BindableType>
		static BindableType* GetEntry(FAutomationTestBase& InTest, FUAFAssetParameterBindings& InBindings, FName InName)
		{
			TValueOrError<BindableType*, EPropertyBagResult> Result = InBindings.Bindings.GetValueStruct<BindableType>(InName);
			if (!InTest.TestTrue(*FString::Printf(TEXT("%s entry exists"), *InName.ToString()), Result.HasValue()))
			{
				return nullptr;
			}
			return Result.GetValue();
		}

		// The first row, depth first, that shows InProperty.
		static TSharedPtr<IDetailTreeNode> FindNode(const TArray<TSharedRef<IDetailTreeNode>>& InNodes, const FProperty* InProperty)
		{
			for (const TSharedRef<IDetailTreeNode>& Node : InNodes)
			{
				const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
				if (Handle.IsValid() && Handle->GetProperty() == InProperty)
				{
					return Node;
				}

				TArray<TSharedRef<IDetailTreeNode>> Children;
				Node->GetChildren(Children, /*bInIgnoreVisibility=*/true);
				if (TSharedPtr<IDetailTreeNode> Found = FindNode(Children, InProperty))
				{
					return Found;
				}
			}
			return nullptr;
		}

		// The baked node that sub tree input InName holds, or null when it holds none or there is no such sub tree input.
		static const TInstancedStruct<FUAFAnimNodeDesc>* FindPoseNode(const FUAFAssetParameterBindings& InBindings, FName InName)
		{
			const FUAFAnimNodeDescEx* SubTree = InBindings.FindSubTree(InName);
			return SubTree != nullptr && SubTree->IsValid() ? &SubTree->Get() : nullptr;
		}

		// Gives entry InName a binding, or reports a test failure.
		static bool Bind(FAutomationTestBase& InTest, FUAFAssetParameterBindings& InBindings, FName InName)
		{
			TValueOrError<FBindableValueBase*, EPropertyBagResult> Result = InBindings.Bindings.GetValueStruct<FBindableValueBase>(InName);
			if (!InTest.TestTrue(*FString::Printf(TEXT("%s entry exists"), *InName.ToString()), Result.HasValue()))
			{
				return false;
			}
			Result.GetValue()->SetBinding(FUAFPropertyBinding());
			return true;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_MirrorsParameterVariables, "Animation.AnimNext.Editor.ParameterBindings.Refresh.MirrorsParameterVariables", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_MirrorsParameterVariables::RunTest(const FString& InParameters)
	{
		const UUAFSharedVariables* Asset = ParameterBindingsRefresh::CreateParameterAsset();

		FUAFAssetParameterBindings Bindings;
		TestTrue(TEXT("The first refresh changes the bag"), Bindings.Refresh(Asset));

		// One entry per Parameter variable, Internal variables excluded.
		TestEqual(TEXT("One entry per Parameter variable"), Bindings.Bindings.GetNumPropertiesInBag(), 2);
		const FPropertyBagPropertyDesc* SpeedDesc = Bindings.Bindings.FindPropertyDescByName(TEXT("Speed"));
		const FPropertyBagPropertyDesc* CountDesc = Bindings.Bindings.FindPropertyDescByName(TEXT("Count"));
		if (!TestNotNull(TEXT("Speed entry"), SpeedDesc) || !TestNotNull(TEXT("Count entry"), CountDesc))
		{
			return false;
		}
		TestTrue(TEXT("Speed binds through FBindableFloat"), SpeedDesc->ValueTypeObject == FBindableFloat::StaticStruct());
		TestTrue(TEXT("Count binds through FBindableInt32"), CountDesc->ValueTypeObject == FBindableInt32::StaticStruct());
		TestNull(TEXT("Internal variables get no entry"), Bindings.Bindings.FindPropertyDescByName(TEXT("Hidden")));

		// New entries take the variable's default as their constant.
		const FBindableFloat* Speed = ParameterBindingsRefresh::GetEntry<FBindableFloat>(*this, Bindings, TEXT("Speed"));
		const FBindableInt32* Count = ParameterBindingsRefresh::GetEntry<FBindableInt32>(*this, Bindings, TEXT("Count"));
		if (Speed == nullptr || Count == nullptr)
		{
			return false;
		}
		TestEqual(TEXT("Speed constant"), Speed->GetConstantValue(), 1.0f);
		TestEqual(TEXT("Count constant"), Count->GetConstantValue(), 3);

		TestFalse(TEXT("A refresh against an unchanged asset changes nothing"), Bindings.Refresh(Asset));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_KeepsEditedEntries, "Animation.AnimNext.Editor.ParameterBindings.Refresh.KeepsEditedEntries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_KeepsEditedEntries::RunTest(const FString& InParameters)
	{
		using FFixture = ParameterBindingsRefresh::FFixture;
		UUAFSharedVariables* Asset = ParameterBindingsRefresh::CreateParameterAsset();

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(Asset);
		FBindableFloat* Speed = ParameterBindingsRefresh::GetEntry<FBindableFloat>(*this, Bindings, TEXT("Speed"));
		if (Speed == nullptr)
		{
			return false;
		}
		Speed->SetConstantValue(9.0f);

		// Promoting Hidden adds an entry, and demoting Count removes its entry.
		FFixture::SetScope(*Asset, TEXT("Hidden"), EUAFVariableScope::Parameter);
		FFixture::SetScope(*Asset, TEXT("Count"), EUAFVariableScope::Internal);
		TestTrue(TEXT("Scope changes change the bag"), Bindings.Refresh(Asset));

		Speed = ParameterBindingsRefresh::GetEntry<FBindableFloat>(*this, Bindings, TEXT("Speed"));
		const FBindableFloat* Hidden = ParameterBindingsRefresh::GetEntry<FBindableFloat>(*this, Bindings, TEXT("Hidden"));
		if (Speed == nullptr || Hidden == nullptr)
		{
			return false;
		}
		TestEqual(TEXT("Speed keeps its authored constant"), Speed->GetConstantValue(), 9.0f);
		TestEqual(TEXT("Hidden takes its default"), Hidden->GetConstantValue(), 2.0f);
		TestNull(TEXT("Count loses its entry"), Bindings.Bindings.FindPropertyDescByName(TEXT("Count")));

		TestTrue(TEXT("A null asset changes the bag"), Bindings.Refresh(nullptr));
		TestEqual(TEXT("A null asset clears the bag"), Bindings.Bindings.GetNumPropertiesInBag(), 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_KeepsBindingsAcrossARebuild, "Animation.AnimNext.Editor.ParameterBindings.Refresh.KeepsBindingsAcrossARebuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_KeepsBindingsAcrossARebuild::RunTest(const FString& InParameters)
	{
		using FFixture = ParameterBindingsRefresh::FFixture;
		UUAFSharedVariables* Asset = ParameterBindingsRefresh::CreateParameterAsset();

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(Asset);
		if (!ParameterBindingsRefresh::Bind(*this, Bindings, TEXT("Speed")))
		{
			return false;
		}

		// Promoting Hidden adds an entry, so the bag is rebuilt around the bound Speed entry.
		FFixture::SetScope(*Asset, TEXT("Hidden"), EUAFVariableScope::Parameter);
		TArray<FName> DroppedBindings;
		TestTrue(TEXT("A new parameter changes the bag"), Bindings.Refresh(Asset, &DroppedBindings));

		const FBindableFloat* Speed = ParameterBindingsRefresh::GetEntry<FBindableFloat>(*this, Bindings, TEXT("Speed"));
		if (Speed == nullptr)
		{
			return false;
		}
		TestTrue(TEXT("Speed keeps its binding across the rebuild"), Speed->HasBinding());
		TestTrue(TEXT("No binding is reported dropped"), DroppedBindings.IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_RetypeReseedsDefault, "Animation.AnimNext.Editor.ParameterBindings.Refresh.RetypeReseedsDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_RetypeReseedsDefault::RunTest(const FString& InParameters)
	{
		// Both enums bind through FBindableEnum, so the entry is carried over rather than recreated.
		const UUAFSharedVariables* TickGroupAsset = ParameterBindingsRefresh::CreateEnumParameterAsset(StaticEnum<ETickingGroup>(), TG_PostPhysics);
		const UUAFSharedVariables* ChannelAsset = ParameterBindingsRefresh::CreateEnumParameterAsset(StaticEnum<ECollisionChannel>(), ECC_Pawn);

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(TickGroupAsset);
		if (!ParameterBindingsRefresh::Bind(*this, Bindings, TEXT("Mode")))
		{
			return false;
		}

		TArray<FName> DroppedBindings;
		TestTrue(TEXT("A retype changes the bag"), Bindings.Refresh(ChannelAsset, &DroppedBindings));

		const FBindableEnum* Mode = ParameterBindingsRefresh::GetEntry<FBindableEnum>(*this, Bindings, TEXT("Mode"));
		if (Mode == nullptr)
		{
			return false;
		}
		TestTrue(TEXT("The entry takes the new enum"), Mode->GetEnumClass() == StaticEnum<ECollisionChannel>());
		TestEqual(TEXT("The entry takes the new default, not zero"), Mode->GetConstantValue(), static_cast<int32>(ECC_Pawn));
		TestFalse(TEXT("The binding to the old type is dropped"), Mode->HasBinding());
		TestTrue(TEXT("The dropped binding is reported"), DroppedBindings == TArray<FName>({ FName(TEXT("Mode")) }));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_RetypeToAnotherBindableReplacesEntry, "Animation.AnimNext.Editor.ParameterBindings.Refresh.RetypeToAnotherBindableReplacesEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_RetypeToAnotherBindableReplacesEntry::RunTest(const FString& InParameters)
	{
		using FFixture = ParameterBindingsRefresh::FFixture;
		const UUAFSharedVariables* FloatAsset = FFixture::CreateAsset({ { TEXT("Value"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter } });
		UUAFSharedVariables* IntAsset = FFixture::CreateAsset({ { TEXT("Value"), EPropertyBagPropertyType::Int32, EUAFVariableScope::Parameter } });
		FFixture::GetVariableDefaults(*IntAsset).SetValueInt32(TEXT("Value"), 7);

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(FloatAsset);
		if (!ParameterBindingsRefresh::Bind(*this, Bindings, TEXT("Value")))
		{
			return false;
		}

		TArray<FName> DroppedBindings;
		TestTrue(TEXT("A retype to another bindable changes the bag"), Bindings.Refresh(IntAsset, &DroppedBindings));

		const FBindableInt32* Value = ParameterBindingsRefresh::GetEntry<FBindableInt32>(*this, Bindings, TEXT("Value"));
		if (Value == nullptr)
		{
			return false;
		}
		TestEqual(TEXT("The new entry takes the new default"), Value->GetConstantValue(), 7);
		TestFalse(TEXT("The new entry has no binding"), Value->HasBinding());
		TestTrue(TEXT("The dropped binding is reported"), DroppedBindings == TArray<FName>({ FName(TEXT("Value")) }));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_MirrorsTheAssetOrder, "Animation.AnimNext.Editor.ParameterBindings.Refresh.MirrorsTheAssetOrder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_MirrorsTheAssetOrder::RunTest(const FString& InParameters)
	{
		using FFixture = ParameterBindingsRefresh::FFixture;
		const UUAFSharedVariables* Forward = FFixture::CreateAsset(
			{
				{ TEXT("First"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Second"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
			});
		const UUAFSharedVariables* Reversed = FFixture::CreateAsset(
			{
				{ TEXT("Second"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("First"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
			});

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(Forward);
		TestTrue(TEXT("A reorder changes the bag"), Bindings.Refresh(Reversed));

		const UPropertyBag* BindingsStruct = Bindings.Bindings.GetPropertyBagStruct();
		if (!TestNotNull(TEXT("The bag has a layout"), BindingsStruct))
		{
			return false;
		}
		const TConstArrayView<FPropertyBagPropertyDesc> Descs = BindingsStruct->GetPropertyDescs();
		if (!TestEqual(TEXT("Both entries remain"), Descs.Num(), 2))
		{
			return false;
		}
		TestTrue(TEXT("The entries follow the asset's order"), Descs[0].Name == FName(TEXT("Second")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_UnsupportedTypeIsSkipped, "Animation.AnimNext.Editor.ParameterBindings.Refresh.UnsupportedTypeIsSkipped", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_UnsupportedTypeIsSkipped::RunTest(const FString& InParameters)
	{
		const UUAFSharedVariables* Asset = ParameterBindingsRefresh::FFixture::CreateAsset(
			{
				{ TEXT("Label"), EPropertyBagPropertyType::String, EUAFVariableScope::Parameter },
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
			});

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(Asset);

		TestNull(TEXT("No bindable holds a string, so it gets no entry"), Bindings.Bindings.FindPropertyDescByName(TEXT("Label")));
		TestNotNull(TEXT("Supported parameters still get an entry"), Bindings.Bindings.FindPropertyDescByName(TEXT("Speed")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindings_SubTreeInputs, "Animation.AnimNext.Editor.ParameterBindings.SubTreeInputs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindings_SubTreeInputs::RunTest(const FString& InParameters)
	{
		const UUAFSharedVariables* Asset = ParameterBindingsRefresh::FFixture::CreateAsset(
			{
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
				{ TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() },
				{ TEXT("RawNode"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFAnimNodeDescEx::StaticStruct() },
				{ TEXT("Offset"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, TBaseStructure<FLinearColor>::Get() },
			});

		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(Asset);

		// Only a sub tree input is a sub tree input.
		// Other structs are plain parameters, a bare FUAFAnimNodeDescEx included.
		TArray<FName> PoseNames;
		Bindings.GetSubTreeInputNames(PoseNames);
		TestTrue(TEXT("The sub tree input is the only sub tree input"), PoseNames == TArray<FName>({ FName(TEXT("Input")) }));

		const FPropertyBagPropertyDesc* InputDesc = Bindings.Bindings.FindPropertyDescByName(TEXT("Input"));
		const FPropertyBagPropertyDesc* RawNodeDesc = Bindings.Bindings.FindPropertyDescByName(TEXT("RawNode"));
		const FPropertyBagPropertyDesc* OffsetDesc = Bindings.Bindings.FindPropertyDescByName(TEXT("Offset"));
		if (!TestNotNull(TEXT("The sub tree input has an entry"), InputDesc)
			|| !TestNotNull(TEXT("The bare FUAFAnimNodeDescEx parameter has an entry"), RawNodeDesc)
			|| !TestNotNull(TEXT("The plain struct parameter has an entry"), OffsetDesc))
		{
			return false;
		}
		TestTrue(TEXT("A sub tree input is a struct bindable"), InputDesc->ValueTypeObject == FBindableStruct::StaticStruct());
		TestTrue(TEXT("A sub tree input is a sub tree input"), Bindings.IsSubTreeInput(TEXT("Input")));
		TestFalse(TEXT("A bare FUAFAnimNodeDescEx parameter is not a sub tree input"), Bindings.IsSubTreeInput(TEXT("RawNode")));
		TestFalse(TEXT("A plain struct parameter is not a sub tree input"), Bindings.IsSubTreeInput(TEXT("Offset")));
		TestFalse(TEXT("A missing name is not a sub tree input"), Bindings.IsSubTreeInput(TEXT("Missing")));

		// The constant keeps the type the bindable expects through every set and reset.
		const auto KeepsItsType = [this, &Bindings](const TCHAR* InWhen)
		{
			const FBindableStruct* Input = ParameterBindingsRefresh::GetEntry<FBindableStruct>(*this, Bindings, TEXT("Input"));
			if (Input != nullptr)
			{
				TestTrue(*FString::Printf(TEXT("The bindable holds a sub tree input %s"), InWhen), Input->GetStructClass() == FUAFSubTreeInput::StaticStruct());
				TestTrue(*FString::Printf(TEXT("The constant is a sub tree input %s"), InWhen), Input->GetConstantValue().GetScriptStruct() == FUAFSubTreeInput::StaticStruct());
			}
		};
		KeepsItsType(TEXT("after the refresh"));

		// A pose round-trips through the entry's constant, and resetting clears the constant.
		TestNull(TEXT("A new sub tree input holds no node"), ParameterBindingsRefresh::FindPoseNode(Bindings, TEXT("Input")));

		FUAFSequencePlayerNodeDesc Clip;
		Clip.NodeName = TEXT("Clip");
		TestTrue(TEXT("A sub tree input can be set"), Bindings.SetSubTreeInput(TEXT("Input"), TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(Clip)));
		const TInstancedStruct<FUAFAnimNodeDesc>* Read = ParameterBindingsRefresh::FindPoseNode(Bindings, TEXT("Input"));
		TestTrue(TEXT("The node set is the node read"), Read != nullptr && Read->GetPtr<FUAFSequencePlayerNodeDesc>() != nullptr && Read->Get().NodeName == TEXT("Clip"));
		KeepsItsType(TEXT("after a set"));

		Bindings.ResetSubTreeInputs();
		TestNull(TEXT("Resetting clears the sub tree input"), ParameterBindingsRefresh::FindPoseNode(Bindings, TEXT("Input")));
		KeepsItsType(TEXT("after a reset"));

		// A pin is the only source of a sub tree input, so setting the constant clears a binding that would win over it.
		if (!ParameterBindingsRefresh::Bind(*this, Bindings, TEXT("Input")))
		{
			return false;
		}
		Bindings.SetSubTreeInput(TEXT("Input"), TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(Clip));
		const FBindableStruct* Input = ParameterBindingsRefresh::GetEntry<FBindableStruct>(*this, Bindings, TEXT("Input"));
		TestTrue(TEXT("Setting a sub tree input clears its binding"), Input != nullptr && !Input->HasBinding());

		ParameterBindingsRefresh::Bind(*this, Bindings, TEXT("Input"));
		Bindings.ResetSubTreeInputs();
		Input = ParameterBindingsRefresh::GetEntry<FBindableStruct>(*this, Bindings, TEXT("Input"));
		TestTrue(TEXT("Resetting a sub tree input clears its binding"), Input != nullptr && !Input->HasBinding());

		// A sub tree is stored as given, modifiers included, where SetSubTreeInput bakes a bare node.
		const FUAFAnimNodeDescEx WithModifier = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(Clip),
			{ TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>() });
		TestTrue(TEXT("A sub tree can be set"), Bindings.SetSubTree(TEXT("Input"), WithModifier));
		const FUAFAnimNodeDescEx* Stored = Bindings.FindSubTree(TEXT("Input"));
		TestTrue(TEXT("The sub tree set keeps its modifiers"), Stored != nullptr && Stored->GetModifiers().Num() == 1);
		TestTrue(TEXT("The sub tree set keeps its base"), Stored != nullptr && Stored->GetBase().GetPtr<FUAFSequencePlayerNodeDesc>() != nullptr);

		TestFalse(TEXT("A plain parameter is not a sub tree input"), Bindings.SetSubTreeInput(TEXT("Offset"), TInstancedStruct<FUAFAnimNodeDesc>()));
		TestFalse(TEXT("A missing name is not a sub tree input"), Bindings.SetSubTreeInput(TEXT("Missing"), TInstancedStruct<FUAFAnimNodeDesc>()));
		TestNull(TEXT("A plain parameter has no sub tree"), Bindings.FindSubTree(TEXT("Offset")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindingsRefresh_CompileKeepsBindingsWithoutAsset, "Animation.AnimNext.Editor.ParameterBindings.Refresh.CompileKeepsBindingsWithoutAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindingsRefresh_CompileKeepsBindingsWithoutAsset::RunTest(const FString& InParameters)
	{
		UUAFAnimTree* AnimTree = ParameterBindingsRefresh::CreateParameterAsset<UUAFAnimTree>();

		FUAFAnimTreeNodeDesc Desc;
		Desc.AnimTree = AnimTree;
		TestTrue(TEXT("A desc with an asset refreshes"), RefreshParameterBindingsForCompile(Desc));
		if (!ParameterBindingsRefresh::Bind(*this, Desc.Parameters, TEXT("Speed")))
		{
			return false;
		}

		// A compile can't tell a cleared asset from one that failed to load.
		Desc.AnimTree = nullptr;
		TestFalse(TEXT("A compile leaves a desc without an asset alone"), RefreshParameterBindingsForCompile(Desc));
		TestEqual(TEXT("The entries survive"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 2);

		// An edit that clears the asset clears the bindings too.
		TArray<FName> DroppedBindings;
		TestTrue(TEXT("An edit refresh clears the bindings"), RefreshParameterBindings(Desc, &DroppedBindings));
		TestEqual(TEXT("The bag is empty"), Desc.Parameters.Bindings.GetNumPropertiesInBag(), 0);
		TestTrue(TEXT("The dropped binding is reported"), DroppedBindings == TArray<FName>({ FName(TEXT("Speed")) }));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBindableUtils_FindBindableStructForType, "Animation.AnimNext.Editor.ParameterBindings.BindableUtils.FindBindableStructForType", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FBindableUtils_FindBindableStructForType::RunTest(const FString& InParameters)
	{
		using EValueType = FAnimNextParamType::EValueType;
		using EContainerType = FAnimNextParamType::EContainerType;

		TestTrue(TEXT("A byte gets a byte binding"), BindableValue::FindBindableStructForType(FAnimNextParamType(EValueType::Byte)) == FBindableByte::StaticStruct());
		TestTrue(TEXT("A byte enum gets an enum binding"),
			BindableValue::FindBindableStructForType(FAnimNextParamType(EValueType::Enum, EContainerType::None, StaticEnum<ECollisionChannel>())) == FBindableEnum::StaticStruct());
		TestNull(TEXT("A class gets no binding"), BindableValue::FindBindableStructForType(FAnimNextParamType(EValueType::Class, EContainerType::None, UObject::StaticClass())));
		TestNull(TEXT("An array of classes gets no binding"), BindableValue::FindBindableStructForType(FAnimNextParamType(EValueType::Class, EContainerType::Array, UObject::StaticClass())));
		TestNull(TEXT("A string gets no binding"), BindableValue::FindBindableStructForType(FAnimNextParamType(EValueType::String)));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindings_MakeDefaultEntryMatchesANewEntry, "Animation.AnimNext.Editor.ParameterBindings.MakeDefaultEntry.MatchesANewEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindings_MakeDefaultEntryMatchesANewEntry::RunTest(const FString& InParameters)
	{
		const UUAFSharedVariables* Asset = ParameterBindingsRefresh::CreateParameterAsset();
		FUAFAssetParameterBindings Bindings;
		Bindings.Refresh(Asset);

		for (const FName Name : { FName(TEXT("Speed")), FName(TEXT("Count")) })
		{
			const TInstancedStruct<FBindableValueBase> Entry = FUAFAssetParameterBindings::MakeDefaultEntry(Asset, Name);
			TValueOrError<FBindableValueBase*, EPropertyBagResult> NewEntry = Bindings.Bindings.GetValueStruct<FBindableValueBase>(Name);
			if (!TestTrue(*FString::Printf(TEXT("%s has a default entry and a new entry"), *Name.ToString()), Entry.IsValid() && NewEntry.HasValue()))
			{
				return false;
			}
			TestTrue(*FString::Printf(TEXT("%s's default entry is its new entry"), *Name.ToString()), Entry.GetScriptStruct()->CompareScriptStruct(Entry.GetMemory(), NewEntry.GetValue(), PPF_None));
		}

		TestFalse(TEXT("An Internal variable has no entry"), FUAFAssetParameterBindings::MakeDefaultEntry(Asset, TEXT("Hidden")).IsValid());
		TestFalse(TEXT("A missing variable has no entry"), FUAFAssetParameterBindings::MakeDefaultEntry(Asset, TEXT("Missing")).IsValid());
		TestFalse(TEXT("A null asset has no entry"), FUAFAssetParameterBindings::MakeDefaultEntry(nullptr, TEXT("Speed")).IsValid());

		// An enum entry has the variable's enum and default.
		const UEnum* ChannelEnum = StaticEnum<ECollisionChannel>();
		const UUAFSharedVariables* EnumAsset = ParameterBindingsRefresh::CreateEnumParameterAsset(ChannelEnum, ECC_Pawn);
		const TInstancedStruct<FBindableValueBase> ModeEntry = FUAFAssetParameterBindings::MakeDefaultEntry(EnumAsset, TEXT("Mode"));
		const FBindableEnum* Mode = ModeEntry.GetPtr<FBindableEnum>();
		if (!TestNotNull(TEXT("Mode has an enum entry"), Mode))
		{
			return false;
		}
		TestTrue(TEXT("Mode has the variable's enum"), Mode->GetEnumClass() == ChannelEnum);
		TestEqual(TEXT("Mode has the variable's default"), Mode->GetConstantValue(), static_cast<int32>(ECC_Pawn));
		TestFalse(TEXT("Mode has no binding"), Mode->HasBinding());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParameterBindings_DetailsEntryResetGivesTheVariableDefault, "Animation.AnimNext.Editor.ParameterBindings.Details.EntryResetGivesTheVariableDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FParameterBindings_DetailsEntryResetGivesTheVariableDefault::RunTest(const FString& InParameters)
	{
		using FFixture = UE::UAF::Tests::FAssetParameterBindingsRefreshTestFixture;

		// An Anim Tree with one enum Parameter, played by an Anim Tree node desc that a details panel shows on its own.
		const UEnum* ChannelEnum = StaticEnum<ECollisionChannel>();
		UUAFAnimTree* AnimTree = FFixture::CreateAsset<UUAFAnimTree>({ { TEXT("Mode"), EPropertyBagPropertyType::Enum, EUAFVariableScope::Parameter, ChannelEnum } });
		FFixture::GetVariableDefaults(*AnimTree).SetValueEnum(TEXT("Mode"), ECC_Pawn, ChannelEnum);

		const TSharedRef<FStructOnScope> DescScope = MakeShared<FStructOnScope>(FUAFAnimTreeNodeDesc::StaticStruct());
		FUAFAnimTreeNodeDesc& Desc = *reinterpret_cast<FUAFAnimTreeNodeDesc*>(DescScope->GetStructMemory());
		Desc.AnimTree = AnimTree;
		RefreshParameterBindings(Desc);
		FBindableEnum* Mode = ParameterBindingsRefresh::GetEntry<FBindableEnum>(*this, Desc.Parameters, TEXT("Mode"));
		const FProperty* ModeProperty = Desc.Parameters.Bindings.GetPropertyBagStruct() != nullptr ? Desc.Parameters.Bindings.GetPropertyBagStruct()->FindPropertyByName(TEXT("Mode")) : nullptr;
		if (Mode == nullptr || !TestNotNull(TEXT("Mode has a property"), ModeProperty))
		{
			return false;
		}

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		const TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		RowGenerator->SetStructure(DescScope);

		const TSharedPtr<IDetailTreeNode> ModeNode = ParameterBindingsRefresh::FindNode(RowGenerator->GetRootTreeNodes(), ModeProperty);
		if (!TestNotNull(TEXT("Mode has a row"), ModeNode.Get()) || !TestNotNull(TEXT("Mode's row is a property row"), ModeNode->GetRow().Get()))
		{
			return false;
		}

		FDetailWidgetRow WidgetRow;
		TSharedPtr<SWidget> NameWidget;
		TSharedPtr<SWidget> ValueWidget;
		ModeNode->GetRow()->GetDefaultWidgets(NameWidget, ValueWidget, WidgetRow);
		const TOptional<FResetToDefaultOverride> Override = WidgetRow.GetCustomResetToDefault();
		if (!TestTrue(TEXT("Mode's row has its own reset"), Override.IsSet()))
		{
			return false;
		}

		const TSharedPtr<IPropertyHandle> ModeHandle = ModeNode->CreatePropertyHandle();
		TestFalse(TEXT("An untouched entry shows no reset"), Override->IsResetToDefaultVisible(ModeHandle));

		Mode->SetConstantValue(static_cast<int32>(ECC_Camera));
		Mode->SetBinding(FUAFPropertyBinding());
		TestTrue(TEXT("A changed entry shows the reset"), Override->IsResetToDefaultVisible(ModeHandle));

		// The reset button runs the handler on the next tick, so call it directly.
		Override->GetPropertyResetToDefaultDelegate().ExecuteIfBound(ModeHandle);

		Mode = ParameterBindingsRefresh::GetEntry<FBindableEnum>(*this, Desc.Parameters, TEXT("Mode"));
		if (Mode == nullptr)
		{
			return false;
		}
		TestFalse(TEXT("The reset entry has no binding"), Mode->HasBinding());
		TestTrue(TEXT("The reset entry keeps the variable's enum"), Mode->GetEnumClass() == ChannelEnum);
		TestEqual(TEXT("The reset entry has the variable's default"), Mode->GetConstantValue(), static_cast<int32>(ECC_Pawn));
		TestFalse(TEXT("The reset hides"), Override->IsResetToDefaultVisible(ModeHandle));
		return true;
	}

	namespace SubTreeInputs
	{
		using FFixture = UE::UAF::Tests::FAssetParameterBindingsRefreshTestFixture;

		// An Anim Tree with one sub tree input per name in InNames, and a sequence player as its root.
		static UUAFAnimTree* CreateTree(TConstArrayView<FName> InNames)
		{
			TArray<FFixture::FVariable> Variables;
			for (const FName Name : InNames)
			{
				Variables.Add({ Name, EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() });
			}

			UUAFAnimTree* Tree = FFixture::CreateAsset<UUAFAnimTree>(Variables);
			Tree->NodeDesc = FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(), {});
			return Tree;
		}

		// Refreshes InNode's parameter bindings as an edit of its descriptor in the details panel does.
		static void EditNodeData(UUAFAnimTreeEdGraphNode& InNode)
		{
			FProperty* NodeDataProperty = UUAFAnimTreeEdGraphNode::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UUAFAnimTreeEdGraphNode, NodeData));
			FPropertyChangedEvent Event(NodeDataProperty);
			InNode.PostEditChangeProperty(Event);
		}

		// The first node of InGraph whose descriptor is a DescType.
		template<typename DescType>
		static UUAFAnimTreeEdGraphNode* FindNodeOfType(const UUAFAnimTreeEdGraph& InGraph)
		{
			for (UEdGraphNode* Node : InGraph.Nodes)
			{
				UUAFAnimTreeEdGraphNode* AnimNode = Cast<UUAFAnimTreeEdGraphNode>(Node);
				if (AnimNode != nullptr && AnimNode->NodeData.GetPtr<DescType>() != nullptr)
				{
					return AnimNode;
				}
			}
			return nullptr;
		}

		// The first row, depth first, that shows a property named InName.
		// Rows that are collapsed, and the rows under them, count only when bInIgnoreVisibility is true.
		static TSharedPtr<IDetailTreeNode> FindNodeByName(const TArray<TSharedRef<IDetailTreeNode>>& InNodes, FName InName, bool bInIgnoreVisibility)
		{
			for (const TSharedRef<IDetailTreeNode>& Node : InNodes)
			{
				const TSharedPtr<IPropertyHandle> Handle = Node->CreatePropertyHandle();
				if (Handle.IsValid() && Handle->GetProperty() != nullptr && Handle->GetProperty()->GetFName() == InName)
				{
					return Node;
				}

				TArray<TSharedRef<IDetailTreeNode>> Children;
				Node->GetChildren(Children, bInIgnoreVisibility);
				if (TSharedPtr<IDetailTreeNode> Found = FindNodeByName(Children, InName, bInIgnoreVisibility))
				{
					return Found;
				}
			}
			return nullptr;
		}

		// The node whose output feeds InPin, or null when nothing does.
		static const UUAFAnimTreeEdGraphNode* GetLinkedNode(const UEdGraphPin* InPin)
		{
			return InPin != nullptr && InPin->LinkedTo.Num() == 1 ? Cast<UUAFAnimTreeEdGraphNode>(InPin->LinkedTo[0]->GetOwningNode()) : nullptr;
		}
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeSubTreeInputs_CompileAndRebuild, "Animation.AnimNext.Editor.AnimTree.SubTreeInputs.CompileAndRebuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeSubTreeInputs_CompileAndRebuild::RunTest(const FString& InParameters)
	{
		using namespace UE::UAF::UncookedOnly::AnimTreeGraph;
		using FFixture = SubTreeInputs::FFixture;

		// The asset's own default for Input, which an unlinked pose input leaves in place.
		UUAFAnimTree* Inner = SubTreeInputs::CreateTree({ TEXT("Input") });
		FUAFSubTreeInput Default;
		Default.SetSubTree(FUAFAnimNodeDescEx::Make(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(), {}));
		FFixture::GetVariableDefaults(*Inner).SetValueStruct(TEXT("Input"), FConstStructView::Make(Default));

		FTestAnimTree Tree;
		FUAFAnimTreeNodeDesc TreeDesc;
		TreeDesc.AnimTree = Inner;
		UUAFAnimTreeEdGraphNode* TreeNode = AddNode(*Tree.Graph, TreeDesc);
		SubTreeInputs::EditNodeData(*TreeNode);

		UEdGraphPin* InputPin = TreeNode->GetInputPin(TEXT("Input"));
		if (!TestNotNull(TEXT("The sub tree input has a pin"), InputPin))
		{
			return false;
		}
		TestTrue(TEXT("The pin is a sub tree input pin"), TreeNode->IsSubTreeInputPin(*InputPin));

		// The node authors the pose as a link, so its entry keeps no copy of the default.
		const FUAFAssetParameterBindings* NodeBindings = FindParameterBindings(TreeNode->NodeData.Get());
		TestTrue(TEXT("The node keeps no copy of the default"), NodeBindings != nullptr && ParameterBindingsRefresh::FindPoseNode(*NodeBindings, TEXT("Input")) == nullptr);

		// A desc outside a graph, as a State Tree task or a layer holds one, has no pins.
		// Its sub tree input starts empty too, so the asset's own default plays in the asset's scope.
		{
			FUAFAnimTreeNodeDesc StandaloneDesc;
			StandaloneDesc.AnimTree = Inner;
			RefreshParameterBindings(StandaloneDesc);
			TestTrue(TEXT("A refresh starts a sub tree input with an empty sub tree"), StandaloneDesc.Parameters.IsSubTreeInput(TEXT("Input"))
				&& ParameterBindingsRefresh::FindPoseNode(StandaloneDesc.Parameters, TEXT("Input")) == nullptr);

			const TInstancedStruct<FBindableValueBase> DefaultEntry = FUAFAssetParameterBindings::MakeDefaultEntry(Inner, TEXT("Input"));
			const FBindableStruct* DefaultPose = DefaultEntry.GetPtr<FBindableStruct>();
			const FUAFSubTreeInput* DefaultSubTree = DefaultPose != nullptr ? DefaultPose->GetConstantValue().GetPtr<FUAFSubTreeInput>() : nullptr;
			TestTrue(TEXT("Reset to Default gives a sub tree input an empty sub tree"), DefaultSubTree != nullptr && !DefaultSubTree->HasSubTree());
		}

		Link(*TreeNode, Tree.GetOutputNodePin());

		// An unlinked pose input compiles to an empty sub tree, so the asset's default plays.
		{
			FCompilerResultsLog Log;
			Log.SetSilentMode(true);
			TestTrue(TEXT("A graph with an unlinked pose input compiles"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log, ECompileReason::Compile));
			TestEqual(TEXT("An unlinked pose input warns"), Log.NumWarnings, 1);

			const FUAFAnimTreeNodeDesc* Compiled = Tree.Asset->NodeDesc.Get().GetPtr<FUAFAnimTreeNodeDesc>();
			TestTrue(TEXT("An unlinked pose input compiles to an empty sub tree"), Compiled != nullptr && ParameterBindingsRefresh::FindPoseNode(Compiled->Parameters, TEXT("Input")) == nullptr);
		}

		// A linked pose input compiles into the parameter's constant.
		UUAFAnimTreeEdGraphNode* Clip = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
		Link(*Clip, InputPin);
		{
			FCompilerResultsLog Log;
			Log.SetSilentMode(true);
			TestTrue(TEXT("A graph with a linked pose input compiles"), CompileGraphToNodeDesc(*Tree.Graph, *Tree.Asset, Log, ECompileReason::Compile));
			TestEqual(TEXT("A linked pose input does not warn"), Log.NumWarnings, 0);

			const FUAFAnimTreeNodeDesc* Compiled = Tree.Asset->NodeDesc.Get().GetPtr<FUAFAnimTreeNodeDesc>();
			const TInstancedStruct<FUAFAnimNodeDesc>* CompiledPose = Compiled != nullptr ? ParameterBindingsRefresh::FindPoseNode(Compiled->Parameters, TEXT("Input")) : nullptr;
			TestTrue(TEXT("The linked node is the parameter's constant"), CompiledPose != nullptr && CompiledPose->GetPtr<FUAFSequencePlayerNodeDesc>() != nullptr);
		}

		// A graph built from the compiled tree turns the constant back into a linked node.
		FTestAnimTree Rebuilt;
		Rebuilt.Asset->NodeDesc = Tree.Asset->NodeDesc;
		InitializeGraphFromNodeDesc(*Rebuilt.Graph, *Rebuilt.Asset);

		const UUAFAnimTreeEdGraphNode* RebuiltTreeNode = SubTreeInputs::FindNodeOfType<FUAFAnimTreeNodeDesc>(*Rebuilt.Graph);
		if (!TestNotNull(TEXT("The rebuilt graph has the Anim Tree node"), RebuiltTreeNode))
		{
			return false;
		}
		const UUAFAnimTreeEdGraphNode* RebuiltClip = SubTreeInputs::GetLinkedNode(RebuiltTreeNode->GetInputPin(TEXT("Input")));
		TestTrue(TEXT("The constant becomes a node linked to the pose input"), RebuiltClip != nullptr && RebuiltClip->NodeData.GetPtr<FUAFSequencePlayerNodeDesc>() != nullptr);

		const FUAFAssetParameterBindings* RebuiltBindings = FindParameterBindings(RebuiltTreeNode->NodeData.Get());
		TestTrue(TEXT("The rebuilt node keeps no copy of the constant"), RebuiltBindings != nullptr && ParameterBindingsRefresh::FindPoseNode(*RebuiltBindings, TEXT("Input")) == nullptr);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeSubTreeInputs_DetailsHideOnlyPinAuthoredEntries, "Animation.AnimNext.Editor.AnimTree.SubTreeInputs.DetailsHideOnlyPinAuthoredEntries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeSubTreeInputs_DetailsHideOnlyPinAuthoredEntries::RunTest(const FString& InParameters)
	{
		using FFixture = SubTreeInputs::FFixture;

		UUAFAnimTree* Inner = FFixture::CreateAsset<UUAFAnimTree>(
			{
				{ TEXT("Input"), EPropertyBagPropertyType::Struct, EUAFVariableScope::Parameter, FUAFSubTreeInput::StaticStruct() },
				{ TEXT("Speed"), EPropertyBagPropertyType::Float, EUAFVariableScope::Parameter },
			});

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		// A graph node authors Input as a pose pin, so its details hide the entry and keep the plain parameter.
		// The bindable customizations need the editor data of a real anim tree, so the node is made through a controller.
		{
			UUAFAnimTree* Outer = UUAFAnimTreeLibrary::CreateAnimTreeAsset(FString(), TEXT("SubTreeInputDetailsTree"));
			UUAFAnimTreeController* Controller = Outer != nullptr ? UUAFAnimTreeLibrary::GetAnimTreeController(Outer) : nullptr;
			if (!TestNotNull(TEXT("Controller"), Controller))
			{
				return false;
			}

			FUAFAnimTreeNodeDesc TreeDesc;
			TreeDesc.AnimTree = Inner;
			RefreshParameterBindings(TreeDesc);
			Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc), FVector2D::ZeroVector, TEXT("Tree"));
			UUAFAnimTreeEdGraphNode* TreeNode = Cast<UUAFAnimTreeEdGraphNode>(Controller->GetNode(TEXT("Tree")));
			if (!TestNotNull(TEXT("The Anim Tree node"), TreeNode))
			{
				return false;
			}

			const TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
			RowGenerator->SetObjects({ TreeNode });

			TestNotNull(TEXT("The graph node's details have an Input entry"), SubTreeInputs::FindNodeByName(RowGenerator->GetRootTreeNodes(), TEXT("Input"), true).Get());
			TestNull(TEXT("The graph node's details hide the Input entry"), SubTreeInputs::FindNodeByName(RowGenerator->GetRootTreeNodes(), TEXT("Input"), false).Get());
			TestNotNull(TEXT("The graph node's details show the Speed entry"), SubTreeInputs::FindNodeByName(RowGenerator->GetRootTreeNodes(), TEXT("Speed"), false).Get());
		}

		// A desc shown on its own, as a State Tree task shows one, has no pins and shows every entry.
		{
			const TSharedRef<FStructOnScope> DescScope = MakeShared<FStructOnScope>(FUAFAnimTreeNodeDesc::StaticStruct());
			FUAFAnimTreeNodeDesc& Desc = *reinterpret_cast<FUAFAnimTreeNodeDesc*>(DescScope->GetStructMemory());
			Desc.AnimTree = Inner;
			RefreshParameterBindings(Desc);

			const TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule.CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
			RowGenerator->SetStructure(DescScope);

			TestNotNull(TEXT("A desc on its own shows the Input entry"), SubTreeInputs::FindNodeByName(RowGenerator->GetRootTreeNodes(), TEXT("Input"), false).Get());
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeSubTreeInputs_RemovedParameterDropsItsLink, "Animation.AnimNext.Editor.AnimTree.SubTreeInputs.RemovedParameterDropsItsLink", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeSubTreeInputs_RemovedParameterDropsItsLink::RunTest(const FString& InParameters)
	{
		using FFixture = SubTreeInputs::FFixture;

		UUAFAnimTree* Inner = SubTreeInputs::CreateTree({ TEXT("Base"), TEXT("Overlay") });

		FTestAnimTree Tree;
		FUAFAnimTreeNodeDesc TreeDesc;
		TreeDesc.AnimTree = Inner;
		UUAFAnimTreeEdGraphNode* TreeNode = AddNode(*Tree.Graph, TreeDesc);
		SubTreeInputs::EditNodeData(*TreeNode);

		UUAFAnimTreeEdGraphNode* Clip = AddNode(*Tree.Graph, FUAFSequencePlayerNodeDesc());
		UEdGraphPin* BasePin = TreeNode->GetInputPin(TEXT("Base"));
		if (!TestNotNull(TEXT("Base has a pin"), BasePin) || !TestNotNull(TEXT("Overlay has a pin"), TreeNode->GetInputPin(TEXT("Overlay"))))
		{
			return false;
		}
		Link(*Clip, BasePin);

		TestFalse(TEXT("Pins that match the descriptor are left alone"), TreeNode->SyncInputPins());

		// Base stops being a Parameter, so its entry and its pin go.
		FFixture::SetScope(*Inner, TEXT("Base"), EUAFVariableScope::Internal);
		TestTrue(TEXT("The refresh drops Base"), RefreshParameterBindings(TreeNode->NodeData.GetMutable()));

		TArray<FName> DroppedLinks;
		TestTrue(TEXT("The pins are rebuilt"), TreeNode->SyncInputPins(&DroppedLinks));
		TestTrue(TEXT("The dropped link is reported"), DroppedLinks == TArray<FName>({ FName(TEXT("Base")) }));
		TestNull(TEXT("Base's pin is gone"), TreeNode->GetInputPin(TEXT("Base")));

		// The one unmatched link and the one free pin would pair up for a descriptor type change, but not for a lost sub tree input.
		const UEdGraphPin* OverlayPin = TreeNode->GetInputPin(TEXT("Overlay"));
		TestTrue(TEXT("The link does not move to another sub tree input"), OverlayPin != nullptr && OverlayPin->LinkedTo.IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeSubTreeInputs_SubtreeRoundTrip, "Animation.AnimNext.Editor.AnimTree.SubTreeInputs.SubtreeRoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeSubTreeInputs_SubtreeRoundTrip::RunTest(const FString& InParameters)
	{
		UUAFAnimTree* Inner = SubTreeInputs::CreateTree({ TEXT("Input") });

		UUAFAnimTree* Outer = UUAFAnimTreeLibrary::CreateAnimTreeAsset(FString(), TEXT("SubTreeInputSubtreeTree"));
		UUAFAnimTreeController* Controller = Outer != nullptr ? UUAFAnimTreeLibrary::GetAnimTreeController(Outer) : nullptr;
		if (!TestNotNull(TEXT("Controller"), Controller))
		{
			return false;
		}

		// A script fills the bindings before it adds the node, so the node is made with its pose pin.
		FUAFAnimTreeNodeDesc TreeDesc;
		TreeDesc.AnimTree = Inner;
		RefreshParameterBindings(TreeDesc);

		Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc), FVector2D::ZeroVector, TEXT("Tree"));
		Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(), FVector2D::ZeroVector, TEXT("ClipA"));
		Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTwoWayBlendDesc>(), FVector2D::ZeroVector, TEXT("Blend"));
		Controller->AddLink(TEXT("ClipA.Pose"), TEXT("Blend.InputA"));
		Controller->AddLink(TEXT("Blend.Pose"), TEXT("Tree.Input"));
		Controller->SetOutputPose(TEXT("Tree"));
		TestEqual(TEXT("The blend feeds the pose input"), Controller->GetLinkedPin(TEXT("Tree.Input")), FString(TEXT("Blend.Pose")));

		// A read keeps each sub tree unbaked, as it keeps FUAFAnimNodeDescEx inputs.
		const TInstancedStruct<FUAFAnimNodeDesc> Whole = Controller->GetSubtreeDesc();
		const FUAFAnimTreeNodeDesc* ReadTree = Whole.GetPtr<FUAFAnimTreeNodeDesc>();
		const FUAFAnimNodeDescEx* SubTree = ReadTree != nullptr ? ReadTree->Parameters.FindSubTree(TEXT("Input")) : nullptr;
		if (!TestNotNull(TEXT("The pose input reads as a sub tree"), SubTree))
		{
			return false;
		}
		TestFalse(TEXT("The sub tree has no baked copy"), SubTree->Get().IsValid());
		const FUAFTwoWayBlendDesc* ReadBlend = SubTree->GetBase().GetPtr<FUAFTwoWayBlendDesc>();
		TestTrue(TEXT("The sub tree holds the blend as its base"), ReadBlend != nullptr && ReadBlend->InputA.GetBase().GetPtr<FUAFSequencePlayerNodeDesc>() != nullptr);

		// Writing the read back rebuilds every node under a pose input, nested inputs included.
		const TArray<FName> Rebuilt = Controller->SetSubtreeDesc(Whole);
		TestEqual(TEXT("Every node is rebuilt"), Rebuilt.Num(), 3);
		TestEqual(TEXT("The blend feeds the pose input again"), Controller->GetLinkedPin(TEXT("Tree.Input")), FString(TEXT("Blend.Pose")));
		TestEqual(TEXT("The clip feeds the blend again"), Controller->GetLinkedPin(TEXT("Blend.InputA")), FString(TEXT("ClipA.Pose")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAnimTreeSubTreeInputs_SubTreeInputNamedPose, "Animation.AnimNext.Editor.AnimTree.SubTreeInputs.SubTreeInputNamedPose", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAnimTreeSubTreeInputs_SubTreeInputNamedPose::RunTest(const FString& InParameters)
	{
		// A sub tree input named Pose gives the node an input pin with the same name as its output pose pin.
		UUAFAnimTree* Inner = SubTreeInputs::CreateTree({ TEXT("Pose") });

		UUAFAnimTree* Outer = UUAFAnimTreeLibrary::CreateAnimTreeAsset(FString(), TEXT("SubTreeInputNamedPoseTree"));
		UUAFAnimTreeController* Controller = Outer != nullptr ? UUAFAnimTreeLibrary::GetAnimTreeController(Outer) : nullptr;
		if (!TestNotNull(TEXT("Controller"), Controller))
		{
			return false;
		}

		FUAFAnimTreeNodeDesc TreeDesc;
		TreeDesc.AnimTree = Inner;
		RefreshParameterBindings(TreeDesc);
		Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAnimTreeNodeDesc>(TreeDesc), FVector2D::ZeroVector, TEXT("Tree"));
		Controller->AddNode(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(), FVector2D::ZeroVector, TEXT("Clip"));

		// Each end of a link resolves in its own direction, so Tree.Pose is the sub tree input as the input and the output pose as the output.
		TestTrue(TEXT("A link into the sub tree input named Pose succeeds"), Controller->AddLink(TEXT("Clip.Pose"), TEXT("Tree.Pose")));
		TestTrue(TEXT("The node's output pose still becomes the output pose"), Controller->SetOutputPose(TEXT("Tree")));

		const UUAFAnimTreeEdGraphNode* TreeNode = Cast<UUAFAnimTreeEdGraphNode>(Controller->GetNode(TEXT("Tree")));
		if (!TestNotNull(TEXT("The Anim Tree node"), TreeNode))
		{
			return false;
		}

		const UUAFAnimTreeEdGraphNode* LinkedNode = SubTreeInputs::GetLinkedNode(TreeNode->GetInputPin(TEXT("Pose")));
		TestTrue(TEXT("The clip feeds the sub tree input"), LinkedNode != nullptr && LinkedNode->NodeData.GetPtr<FUAFSequencePlayerNodeDesc>() != nullptr);

		const UEdGraphPin* OutputPin = TreeNode->GetOutputPin();
		TestTrue(TEXT("The node's output pose feeds the graph output"), OutputPin != nullptr && !OutputPin->LinkedTo.IsEmpty());
		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
