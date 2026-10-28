// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigNodeKnowledgeProvider.h"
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
	}

	virtual void ShutdownModule() override
	{
		// Unregister first, or the registry holds a provider already unbound from the RigVM registry.
		if (NodeProvider.IsValid())
		{
			UE::KnowledgeBase::FKnowledgeBaseRegistry::Get().UnregisterProvider(NodeProvider->GetAlias());
			NodeProvider.Reset();
		}
	}

private:
	TSharedPtr<FControlRigNodeKnowledgeProvider> NodeProvider;
};

IMPLEMENT_MODULE(FControlRigKnowledgeBaseModule, ControlRigKnowledgeBase)
