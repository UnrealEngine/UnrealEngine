// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedSourceControl.h"

namespace UE::FileSandboxCore
{
FSandboxedSourceControl::FSandboxedSourceControl(FSandboxInstance& InSandboxInstance)
	: SandboxInstance(InSandboxInstance)
	, SourceControlProviderProxy(InSandboxInstance)
	, Override(SourceControlProviderProxy)
{
	Override.OnProxiedProviderChanged().AddLambda([this](ISourceControlProvider& InRestoreProvider)
	{
		SourceControlProviderProxy.SetUnderlyingSourceControlProvider(&InRestoreProvider);
	});
}
}
