// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ControlRigNodeKnowledgeProvider.h"
#include "ControlRigModuleKnowledgeProvider.h"
#include "ControlRigPythonKnowledgeProvider.h"
#include "KnowledgeBaseRegistry.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Templates/SharedPointer.h"

class FControlRigKnowledgeBaseModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NodeProvider = MakeShared<FControlRigNodeKnowledgeProvider>();
		UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().RegisterProvider(NodeProvider.ToSharedRef());

		PythonProvider = MakeShared<FControlRigPythonKnowledgeProvider>();
		UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().RegisterProvider(PythonProvider.ToSharedRef());

		ModuleProvider = MakeShared<FControlRigModuleKnowledgeProvider>();
		UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().RegisterProvider(ModuleProvider.ToSharedRef());
	}

	virtual void ShutdownModule() override
	{
		// Unregister first, or the registry holds a provider already unbound from the RigVM registry.
		if (NodeProvider.IsValid())
		{
			UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().UnregisterProvider(NodeProvider->GetAlias());
			NodeProvider.Reset();
		}
		if (PythonProvider.IsValid())
		{
			UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().UnregisterProvider(PythonProvider->GetAlias());
			PythonProvider.Reset();
		}
		if (ModuleProvider.IsValid())
		{
			UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().UnregisterProvider(ModuleProvider->GetAlias());
			ModuleProvider.Reset();
		}
	}

private:
	TSharedPtr<FControlRigNodeKnowledgeProvider> NodeProvider;
	TSharedPtr<FControlRigPythonKnowledgeProvider> PythonProvider;
	TSharedPtr<FControlRigModuleKnowledgeProvider> ModuleProvider;
};

IMPLEMENT_MODULE(FControlRigKnowledgeBaseModule, ControlRigKnowledgeBase)
