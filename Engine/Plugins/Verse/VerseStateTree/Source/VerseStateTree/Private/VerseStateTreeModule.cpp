// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "IVerseCustomAttributeHandler.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseStruct.h"

#define LOCTEXT_NAMESPACE "VerseStateTreeModule"

namespace UE::VerseStateTree
{

static FName Attribute_editable_state_tree_task = "editable_state_tree_task";
static FName Attribute_editable_state_tree_param = "editable_state_tree_param";

class FVerseSimulationAttribHandler : public IVerseCustomAttributeHandler
{
public:
	void RegisterHandlerForAttributes()
	{
		// Note that even though meta attributes are a no-op in non-editor (i.e. server) builds, we still want to process them, since the compiler will still emit the task

		ensure(!IVerseCustomAttributeHandler::AttributeHandlers.Contains(Attribute_editable_state_tree_task));
		IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_editable_state_tree_task, this);
		ensure(!IVerseCustomAttributeHandler::AttributeHandlers.Contains(Attribute_editable_state_tree_param));
		IVerseCustomAttributeHandler::AttributeHandlers.Add(Attribute_editable_state_tree_param, this);
	}
	void Unregister()
	{
		IVerseCustomAttributeHandler::AttributeHandlers.Remove(Attribute_editable_state_tree_task);
		IVerseCustomAttributeHandler::AttributeHandlers.Remove(Attribute_editable_state_tree_param);
	}

	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FClassDefinition& Definition, TArray<FString>& OutErrorMessages) override
	{
		return false;
	}
	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FDataDefinition& Definition, TArray<FString>& OutErrorMessages) override
	{
		if (FProperty* UeProperty = Definition.UeProperty)
		{
#if WITH_EDITOR
			UeProperty->SetMetaData(Attribute_editable_state_tree_param, TEXT(""));
#endif
			return true;
		}

		OutErrorMessages.Add(TEXT("The property doesn't exist."));
		return false;
	}
	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FFunctionDefinition& Definition, TArray<FString>& OutErrorMessages) override
	{
		if (UFunction* UeFunction = Definition.UeFunction)
		{
#if WITH_EDITOR
			UeFunction->SetMetaData(Attribute_editable_state_tree_task, TEXT(""));
#endif
			return true;
		}

		OutErrorMessages.Add(TEXT("The function doesn't exist."));
		return false;
	}
	virtual bool ProcessAttribute(const CAttributeValue& Payload, const FEnumDefinition& Definition, TArray<FString>& OutErrorMessages) override
	{
		return false;
	}
};

class FModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		AttribHandler.RegisterHandlerForAttributes();
	}
	
	virtual void ShutdownModule() override
	{
		AttribHandler.Unregister();
	}

private:
	FVerseSimulationAttribHandler AttribHandler;
};

} //namespace UE::VerseStateTree

IMPLEMENT_MODULE(UE::VerseStateTree::FModule, VerseStateTree);

#undef LOCTEXT_NAMESPACE
