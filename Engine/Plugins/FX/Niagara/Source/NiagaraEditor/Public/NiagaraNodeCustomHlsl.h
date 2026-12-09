// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraNodeCustomCode.h"
#include "NiagaraNodeCustomHlsl.generated.h"

/**
 * A Custom Code node with a hand written hlsl body, compiled as written. It can do anything a shader can, so a host that
 * does not trust its content refuses it by making this class unreferenceable.
 */
UCLASS(MinimalAPI, HideCategories = "Code")
class UNiagaraNodeCustomHlsl : public UNiagaraNodeCustomCode
{
	GENERATED_BODY()

public:
	virtual FText GetLanguageDisplayName() const override
	{
		return INVTEXT("HLSL");
	}

	virtual bool IsOfferedInGraphMenu() const override;
	virtual void SetDefaultCode() override;

	virtual void GetIncludeFilePaths(TArray<FNiagaraCustomHlslInclude>& OutCustomHlslIncludeFilePaths) const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	TConstArrayView<FFilePath> GetAbsoluteIncludeFilePaths() const
	{
		return AbsoluteIncludeFilePaths;
	}

	TConstArrayView<FString> GetVirtualIncludeFilePaths() const
	{
		return VirtualIncludeFilePaths;
	}

	void SetIncludeFilePaths(TConstArrayView<FFilePath> InAbsoluteIncludeFilePaths, TConstArrayView<FString> InVirtualIncludeFilePaths)
	{
		Modify();
		AbsoluteIncludeFilePaths = TArray<FFilePath>(InAbsoluteIncludeFilePaths);
		VirtualIncludeFilePaths = TArray<FString>(InVirtualIncludeFilePaths);
	}

private:
	// Links to hlsl files that will be included by the translator. These external files are not watched by the engine, so changes to them do not automatically trigger a recompile of Niagara scripts.
	UPROPERTY(EditAnywhere, Category = "HLSL")
	TArray<FFilePath> AbsoluteIncludeFilePaths;

	// Links to hlsl files that will be included by the translator. These paths are resolved with the virtual shader paths registered in the engine.
	// For example, /Plugin/FX/Niagara maps to /Engine/Plugins/FX/Niagara/Shaders. Custom mappings can be added via AddShaderSourceDirectoryMapping().
	UPROPERTY(EditAnywhere, Category = "HLSL")
	TArray<FString> VirtualIncludeFilePaths;
};
