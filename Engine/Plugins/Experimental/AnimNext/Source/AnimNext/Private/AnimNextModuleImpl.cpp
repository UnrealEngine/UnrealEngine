// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextModuleImpl.h"
#include "AnimNextConfig.h"
#include "DataRegistry.h"
#include "IUniversalObjectLocatorModule.h"
#include "RigVMRuntimeDataRegistry.h"
#include "UniversalObjectLocator.h"
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendProfile.h"
#include "Component/AnimNextComponent.h"
#include "Curves/CurveFloat.h"
#include "Module/AnimNextModuleInstance.h"
#include "Modules/ModuleManager.h"
#include "Param/AnimNextActorLocatorFragment.h"
#include "Param/AnimNextComponentLocatorFragment.h"
#include "Param/AnimNextObjectCastLocatorFragment.h"
#include "Param/AnimNextObjectFunctionLocatorFragment.h"
#include "Param/AnimNextObjectPropertyLocatorFragment.h"
#include "Param/AnimNextTag.h"
#include "RigVMCore/RigVMRegistry.h"
#include "Variables/AnimNextFieldPath.h"
#include "Variables/AnimNextSoftFunctionPtr.h"
#include "RigVMCore/RigVMGraphFunctionDefinition.h"
#include "HierarchyTable.h"

#define LOCTEXT_NAMESPACE "AnimNextModule"

namespace UE::AnimNext
{
	void FAnimNextModuleImpl::StartupModule()
	{
		GetMutableDefault<UAnimNextConfig>()->LoadConfig();

		FRigVMRegistry& RigVMRegistry = FRigVMRegistry::Get();
		static TPair<UClass*, FRigVMRegistry::ERegisterObjectOperation> const AllowedObjectTypes[] =
		{
			{ UAnimSequence::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UBlendSpace::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UScriptStruct::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UBlendProfile::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UCurveFloat::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UAnimNextComponent::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UAnimNextModule::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
			{ UHierarchyTable::StaticClass(), FRigVMRegistry::ERegisterObjectOperation::Class },
		};

		RigVMRegistry.RegisterObjectTypes(AllowedObjectTypes);

		static UScriptStruct* const AllowedStructTypes[] =
		{
			FAnimNextScope::StaticStruct(),
			FAnimNextEntryPoint::StaticStruct(),
			FUniversalObjectLocator::StaticStruct(),
			FAnimNextFieldPath::StaticStruct(),
			FAnimNextSoftFunctionPtr::StaticStruct(),
			FRigVMGraphFunctionHeader::StaticStruct(),
			TBaseStructure<FGuid>::Get(),
			FRigVMVariant::StaticStruct(),
		};

		RigVMRegistry.RegisterStructTypes(AllowedStructTypes);

		Private::CacheAllModuleEvents();
		FDataRegistry::Init();

		FRigVMRuntimeDataRegistry::Init();

		UE::UniversalObjectLocator::IUniversalObjectLocatorModule& UolModule = FModuleManager::Get().LoadModuleChecked<UE::UniversalObjectLocator::IUniversalObjectLocatorModule>("UniversalObjectLocator");
		FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::ObjectSystemReady,
			[&UolModule]
			{
				{
					UE::UniversalObjectLocator::FFragmentTypeParameters FragmentTypeParams("animobjfunc", LOCTEXT("AnimNextObjectFunctionFragment", "Function"));
					FragmentTypeParams.PrimaryEditorType = "AnimNextObjectFunction";
					FAnimNextObjectFunctionLocatorFragment::FragmentType = UolModule.RegisterFragmentType<FAnimNextObjectFunctionLocatorFragment>(FragmentTypeParams);
				}
				{
					UE::UniversalObjectLocator::FFragmentTypeParameters FragmentTypeParams("animobjprop", LOCTEXT("AnimNextObjectPropertyFragment", "Property"));
					FragmentTypeParams.PrimaryEditorType = "AnimNextObjectProperty";
					FAnimNextObjectPropertyLocatorFragment::FragmentType = UolModule.RegisterFragmentType<FAnimNextObjectPropertyLocatorFragment>(FragmentTypeParams);
				}
				{
					UE::UniversalObjectLocator::FFragmentTypeParameters FragmentTypeParams("animobjcast", LOCTEXT("AnimNextCastFragment", "Cast"));
					FragmentTypeParams.PrimaryEditorType = "AnimNextObjectCast";
					FAnimNextObjectCastLocatorFragment::FragmentType = UolModule.RegisterFragmentType<FAnimNextObjectCastLocatorFragment>(FragmentTypeParams);
				}
				{
					UE::UniversalObjectLocator::FFragmentTypeParameters FragmentTypeParams("animcomp", LOCTEXT("AnimNextComponentFragment", "AnimNextComponent"));
					FragmentTypeParams.PrimaryEditorType = "AnimNextComponent";
					FAnimNextComponentLocatorFragment::FragmentType = UolModule.RegisterFragmentType<FAnimNextComponentLocatorFragment>(FragmentTypeParams);
				}
				{
					UE::UniversalObjectLocator::FFragmentTypeParameters FragmentTypeParams("animactor", LOCTEXT("AnimNextActorFragment", "AnimNextActor"));
					FragmentTypeParams.PrimaryEditorType = "AnimNextActor";
					FAnimNextActorLocatorFragment::FragmentType = UolModule.RegisterFragmentType<FAnimNextActorLocatorFragment>(FragmentTypeParams);
				}
			});

	}

	void FAnimNextModuleImpl::ShutdownModule()
	{
		FRigVMRuntimeDataRegistry::Destroy();
		FDataRegistry::Destroy();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::AnimNext::FAnimNextModuleImpl, AnimNext)
