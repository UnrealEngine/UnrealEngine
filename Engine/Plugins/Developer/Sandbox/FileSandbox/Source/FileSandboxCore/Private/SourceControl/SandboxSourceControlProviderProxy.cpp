// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxSourceControlProviderProxy.h"

#include "Features/IModularFeatures.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"

namespace UE::FileSandboxCore
{
namespace Private
{
static bool IsProhibitedOp(const FSourceControlOperationRef& InOperation)
{
	const FName OpName = InOperation->GetName();
	// We're not supposed to alter source control state while in sandbox - we touch the files directly and only affect source control when persisting.
	// Some editor operations issue a revert followed by file op, e.g. deleting an edited asset will first revert the asset, then delete it.
	return OpName == TEXT("Revert")	
		// This would show a popup a status update widget, don't show it in sandbox.
		|| OpName == TEXT("UpdateStatus"); 
}
	
static TOptional<ECommandResult::Type> HandleSandboxedOp(const FSourceControlOperationRef& InOperation, const TArray<FString>& InFiles)
{
	const FName OpName = InOperation->GetName();
	
	// Edits should not show up in the external source control programming until they are persisted by the sandbox
	if (OpName == TEXT("CheckOut"))
	{
		return ECommandResult::Succeeded;
	}
	
	// Added files should not show up in the external source control programming until they are persisted by the sandbox
	if (OpName == TEXT("MarkForAdd"))
	{
		return ECommandResult::Succeeded;
	}
	
	// The contract ISourceControlProvider handles deleting the file. We'll just reroute it to our sandbox. 
	// If the changes end up being persisted, the source control changes will be routed to the real source control then.
	if (OpName == TEXT("Delete"))
	{
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		bool bAllSuccessful = true;
		for (const FString& InFile : InFiles)
		{
			bAllSuccessful &= PlatformFile.DeleteFile(*InFile);
		}
		return bAllSuccessful ? ECommandResult::Succeeded : ECommandResult::Failed;
	}
	
	return {};
}
}
	
FSandboxSourceControlProviderProxy::FSandboxSourceControlProviderProxy(FSandboxInstance& InInstance)
	: Super(&ISourceControlModule::Get().GetProvider())
	, Instance(InInstance)
{
	IModularFeatures::Get().RegisterModularFeature("SourceControl", this);
}

FSandboxSourceControlProviderProxy::~FSandboxSourceControlProviderProxy()
{
	IModularFeatures::Get().UnregisterModularFeature("SourceControl", this);
}

const FName& FSandboxSourceControlProviderProxy::GetName() const
{
	static FName Name(TEXT("File Sandbox"));
	return Name;
}

ECommandResult::Type FSandboxSourceControlProviderProxy::Execute(
	const FSourceControlOperationRef& InOperation,
	FSourceControlChangelistPtr InChangelist, const TArray<FString>& InFiles, EConcurrency::Type InConcurrency,
	const FSourceControlOperationComplete& InOperationCompleteDelegate
	)
{
	// Handle forwarding equivalents of edit, add, and remove to sandbox.
	if (const TOptional<ECommandResult::Type> Result = Private::HandleSandboxedOp(InOperation, InFiles))
	{
		return *Result;
	}
	
	if (Private::IsProhibitedOp(InOperation))
	{
		return ECommandResult::Succeeded;
	}
	
	return Super::Execute(InOperation, InChangelist, InFiles, InConcurrency, InOperationCompleteDelegate);
}
}
