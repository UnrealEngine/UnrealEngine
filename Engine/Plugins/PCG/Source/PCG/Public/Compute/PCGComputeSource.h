// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/IPCGCodeEditorTextProvider.h"

#include "ComputeFramework/ComputeSource.h"

#include "PCGComputeSource.generated.h"

#if WITH_EDITOR
class UPCGComputeSource;
DECLARE_MULTICAST_DELEGATE_OneParam(FOnPCGComputeSourceModified, const UPCGComputeSource*);
#endif // WITH_EDITOR

UCLASS(MinimalAPI)
class UPCGComputeSource : public UComputeSource, public IPCGCodeEditorTextProvider
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditUndo() override;
	//~Begin UObject interface
#endif

	//~ Begin UComputeSource Interface.
	PCG_API FString GetSource() const override;
	PCG_API FString GetVirtualPath() const override;
	//~ End UComputeSource Interface.

#if WITH_EDITOR
	//~Begin IPCGCodeEditorTextProvider interface
	FString GetDeclarationsText() const override { return {}; }
	FString GetSourceText() const override { return GetSource(); }
	FString GetFunctionsText() const override { return {}; }
	void SetSourceText(const FString& InText) override;
	void SetFunctionsText(const FString& InText) override {}
	bool IsReadOnly() const override { return false; }
	//~End IPCGCodeEditorTextProvider interface
	
	PCG_API void SetSource(const FString& InSource);

	static FOnPCGComputeSourceModified OnModifiedDelegate;
#endif

#if WITH_EDITORONLY_DATA
protected:
	UPROPERTY(EditAnywhere, Category = "Source", meta = (DisplayAfter = "AdditionalSources"))
	FString Source;
#endif

	// Deprecated section
#if WITH_EDITOR
public:
	UE_DEPRECATED(5.8, "Use GetSourceText() instead")
	FString GetShaderText() const { return GetSource(); }
	UE_DEPRECATED(5.8, "Use GetFunctionsText() instead")
	FString GetShaderFunctionsText() const { return {}; }
	UE_DEPRECATED(5.8, "Use SetFunctionsText() instead")
	void SetShaderFunctionsText(const FString& InText) {}
	UE_DEPRECATED(5.8, "Use IsReadOnly() instead")
	bool IsShaderTextReadOnly() const { return false; }
#endif
};

/** Compute source whose HLSL is read from a shader file. */
UCLASS(MinimalAPI)
class UPCGShaderFileComputeSource : public UComputeSource
{
	GENERATED_BODY()

public:
	//~ Begin UComputeSource Interface.
	PCG_API FString GetSource() const override;
	FString GetVirtualPath() const override;
	//~ End UComputeSource Interface.

#if WITH_EDITOR
	void SetShaderFilePath(const FString& InShaderFilePath) { ShaderFilePath = InShaderFilePath; }
#endif

#if WITH_EDITORONLY_DATA
protected:
	UPROPERTY()
	FString ShaderFilePath;
#endif
};
