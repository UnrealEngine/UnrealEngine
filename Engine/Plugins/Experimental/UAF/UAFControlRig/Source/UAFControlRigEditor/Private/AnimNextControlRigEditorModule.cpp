// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextControlRigEditorModule.h"
#include "Modules/ModuleManager.h"
#include "RigVMCore/RigVMRegistry.h"
#include "ControlRigDescCustomization.h"
#include "ControlRigTraitCustomization.h"
#include "ControlRigTrait.h"
#include "ControlRig.h"
#include "IAnimNextEditorModule.h"
#include "AnimGraphUncookedOnlyUtils.h"
#include "AnimNextEdGraphNode.h"
#include "ControlRigBlueprintLegacy.h"
#include "IWorkspaceEditorModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Class.h"
#include "Editor/EditorEngine.h"
#include "K2Node.h"
#include "UAFAnimNodeDescFactory.h"
#include "UAFAnimNodeDescFactory.h"
#include "Animation/Skeleton.h"
#include "UAF/AnimNodes/UAFControlRigNode.h"
#include "EdGraph/RigVMEdGraphPanelPinFactory.h"
#include "EdGraph/RigVMEdGraphSchema.h"
#include "SGraphPin.h"
#include "SUAFLabelBindingGraphPin.h"
#include "UAF/AbstractSkeleton/LabelBinding.h"

extern UNREALED_API UEditorEngine* GEditor;

namespace UE::UAF::ControlRig::Editor
{

struct FUAFLabelBindingPinType
{
	UScriptStruct* BindingStruct;
	const UScriptStruct* AttributeStruct;
};

static TConstArrayView<FUAFLabelBindingPinType> GetUAFLabelBindingPinTypes()
{
	static const FUAFLabelBindingPinType PinTypes[] =
	{
		{ FUAFFloatLabelBinding::StaticStruct(),         FUAFFloatLabelBinding::FAttributeType::StaticStruct() },
		{ FUAFIntegerLabelBinding::StaticStruct(),       FUAFIntegerLabelBinding::FAttributeType::StaticStruct() },
		{ FUAFVectorLabelBinding::StaticStruct(),        FUAFVectorLabelBinding::FAttributeType::StaticStruct() },
		{ FUAFQuaternionLabelBinding::StaticStruct(),    FUAFQuaternionLabelBinding::FAttributeType::StaticStruct() },
		{ FUAFTransformLabelBinding::StaticStruct(),     FUAFTransformLabelBinding::FAttributeType::StaticStruct() },
		{ FUAFBoneTransformLabelBinding::StaticStruct(), FUAFBoneTransformLabelBinding::FAttributeType::StaticStruct() },
	};
	return PinTypes;
}

void FAnimNextControlRigEditorModule::StartupModule()
{
	static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
	{
		{ UControlRig::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::ClassAndChildren },
		{ UClass::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		{ USkeleton::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
	};

	static UScriptStruct* const AllowedStructTypes[] =
	{
		FInputScaleBias::StaticStruct(),
		FInputAlphaBoolBlend::StaticStruct(),
	};

	FRigVMRegistry& RigVMRegistry = FRigVMRegistry::Get();
	RigVMRegistry.RegisterObjectTypes(AllowedObjectTypes);
	RigVMRegistry.RegisterStructTypes(AllowedStructTypes);

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	// This generates all the Details panel ControlRig specific data and enables programmatic pin generation
	PropertyModule.RegisterCustomPropertyTypeLayout(
		"ControlRigTraitSharedData",
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<UE::UAF::Editor::FControlRigTraitSharedDataCustomization>(); }));
	PropertyModule.RegisterCustomPropertyTypeLayout(
		"ControlRigTraitSharedData_v2",
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<UE::UAF::Editor::FControlRigTraitSharedDataCustomization>(); }));
	PropertyModule.RegisterCustomPropertyTypeLayout(
		"UAFControlRigDesc",
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<UE::UAF::Editor::FControlRigDescCustomization>(); }));

	UE::UAF::Editor::IAnimNextEditorModule& AnimNextEditorModule = FModuleManager::LoadModuleChecked<UE::UAF::Editor::IAnimNextEditorModule>("UAFEditor");

	OnNodeDblClickDelegateHandle = AnimNextEditorModule.RegisterNodeDblClickHandler(UE::UAF::Editor::IAnimNextEditorModule::FNodeDblClickNotificationDelegate::CreateLambda([](const Workspace::FWorkspaceEditorContext& InContext, const UEdGraphNode* InNode)
		{
			if (const UAnimNextEdGraphNode* RigVMEdGraphNode = Cast<UAnimNextEdGraphNode>(InNode))
			{
				const URigVMNode* ModelNode = RigVMEdGraphNode->GetModelNode();

				if (UncookedOnly::FAnimGraphUtils::IsTraitStackNode(ModelNode))
				{
					static const FString ControlRigTraitName = FString(TEXT("FControlRigTrait"));
					static const FString ControlRigClassPinName = FString(TEXT("ControlRigClass"));

					const TArray<URigVMPin*> TraitPins = ModelNode->GetTraitPins();
					for (const URigVMPin* TraitPin : TraitPins)
					{
						if (TraitPin->GetName() == ControlRigTraitName)
						{
							for (const URigVMPin* SubPin : TraitPin->GetSubPins())
							{
								if (SubPin->GetName() == ControlRigClassPinName)
								{
									if (UClass* ResultClass = UClass::TryFindTypeSlow<UClass>(SubPin->GetDefaultValue()))
									{
										if (TSharedPtr<Workspace::IWorkspaceEditor> WorkspaceEditor = InContext.WorkspaceEditor)
										{
											// Control Rig is not integrated in AnimNext, so we open the whole BlueprintEditor for the asset
											GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(ResultClass->ClassGeneratedBy);
											break;
										}
									}
								}
							}
						}
					}
				}
			}
		}));
	
	ControlRigBPClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFControlRigDesc, UControlRigBlueprint>(
		[](UControlRigBlueprint* ControlRig)
			{
				FUAFControlRigDesc ControlRigDesc;
				ControlRigDesc.SetControlRigReference(ControlRig->GetControlRigAssetReference());
				if (UObject* Skeleton = ControlRig->GetSourceHierarchyImport().Get())
				{
					ControlRigDesc.SetSkeleton(Cast<USkeleton>(Skeleton));
				}
				return ControlRigDesc;
			});
	
	ControlRigAssetClassPath = FUAFAnimNodeDataFactory::RegisterAsset<FUAFControlRigDesc, UControlRigRuntimeAsset>(
	[](UControlRigRuntimeAsset* ControlRig)
		{
			FUAFControlRigDesc ControlRigDesc;
			ControlRigDesc.SetControlRigReference(ControlRig->GetControlRigAssetReference());
			if (UObject* Skeleton = ControlRig->GetSourceHierarchyImport().Get())
			{
				ControlRigDesc.SetSkeleton(Cast<USkeleton>(Skeleton));
			}
			return ControlRigDesc;
		});

	for (const FUAFLabelBindingPinType& PinType : GetUAFLabelBindingPinTypes())
	{
		RigVMRegistry.RegisterStructTypes({ PinType.BindingStruct });

		FRigVMEdGraphPanelPinFactory::RegisterCustomStructPinWidgetProvider(
			PinType.BindingStruct,
			FRigVMOnCreateCustomStructPinWidget::CreateLambda([AttributeStruct = PinType.AttributeStruct](UEdGraphPin* InPin) -> TSharedPtr<SGraphPin>
			{
				return SNew(SUAFLabelBindingGraphPin, InPin)
					.LabelRequiredType(AttributeStruct);
			}));

		URigVMEdGraphSchema::RegisterEditableStruct(PinType.BindingStruct);
	}
}

void FAnimNextControlRigEditorModule::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded("UAFEditor"))
	{
		UE::UAF::Editor::IAnimNextEditorModule& AnimNextEditorModule = FModuleManager::LoadModuleChecked<UE::UAF::Editor::IAnimNextEditorModule>("UAFEditor");

		AnimNextEditorModule.UnregisterNodeDblClickHandler(OnNodeDblClickDelegateHandle);
	}
	
	FUAFAnimNodeDataFactory::UnregisterAsset(ControlRigBPClassPath);
	FUAFAnimNodeDataFactory::UnregisterAsset(ControlRigAssetClassPath);

	for (const FUAFLabelBindingPinType& PinType : GetUAFLabelBindingPinTypes())
	{
		FRigVMEdGraphPanelPinFactory::UnregisterCustomStructPinWidgetProvider(PinType.BindingStruct);
		URigVMEdGraphSchema::UnregisterEditableStruct(PinType.BindingStruct);
	}
}

} // end namespace

IMPLEMENT_MODULE(UE::UAF::ControlRig::Editor::FAnimNextControlRigEditorModule, UAFControlRigEditor)
