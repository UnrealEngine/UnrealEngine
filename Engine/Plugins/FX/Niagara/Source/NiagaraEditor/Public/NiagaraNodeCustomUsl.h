// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraNodeCustomCode.h"
#include "NiagaraNodeCustomUsl.generated.h"

/**
 * A Custom Code node written in USL, Unreal Shading Language: a restricted subset of hlsl with typed locals, math, a fixed
 * set of intrinsics, data interface calls and if/else. Compiled by the editor, so it is safe in content the host does not
 * trust.
 */
UCLASS(MinimalAPI, HideCategories = "HLSL")
class UNiagaraNodeCustomUsl : public UNiagaraNodeCustomCode
{
	GENERATED_UCLASS_BODY()

public:
	virtual bool IsGeneratedCode() const override
	{
		return true;
	}

	virtual FText GetLanguageDisplayName() const override
	{
		return INVTEXT("USL");
	}

	virtual FText GetTooltipText() const override;
	virtual void SetDefaultCode() override;
	virtual void GetNodeContextMenuActions(class UToolMenu* Menu, class UGraphNodeContextMenuContext* Context) const override;

protected:
	virtual bool CompileCode(FString& OutHlsl, TArray<FText>& OutErrors) const override;
	virtual bool ParseCodeImports(TArray<UE::Niagara::CustomCode::FImport>& OutImports) const override;
};
