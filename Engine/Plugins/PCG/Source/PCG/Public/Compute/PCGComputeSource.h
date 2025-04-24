// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/IPCGNodeSourceTextProvider.h"

#include "ComputeFramework/ComputeSource.h"

#include "PCGComputeSource.generated.h"

UCLASS()
class PCG_API UPCGComputeSource : public UComputeSource, public IPCGNodeSourceTextProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeSource Interface.
	FString GetSource() const override;
	FString GetVirtualPath() const override;
	//~ End UComputeSource Interface.

#if WITH_EDITOR
	//~Begin IPCGNodeSourceTextProvider interface
	FString GetShaderText() const override { return GetSource(); }
	FString GetDeclarationsText() const override { return {}; }
	FString GetShaderFunctionsText() const override { return {}; }
	void SetShaderFunctionsText(const FString& NewFunctionsText) override {}
	void SetShaderText(const FString& NewText) override { SetSource(NewText); }
	bool IsShaderTextReadOnly() const override { return false; }
	//~End IPCGNodeSourceTextProvider interface

	void SetSource(const FString& InSource);
#endif

#if WITH_EDITORONLY_DATA
protected:
	UPROPERTY(EditAnywhere, Category = "Source", meta = (DisplayAfter = "AdditionalSources"))
	FString Source;
#endif
};
