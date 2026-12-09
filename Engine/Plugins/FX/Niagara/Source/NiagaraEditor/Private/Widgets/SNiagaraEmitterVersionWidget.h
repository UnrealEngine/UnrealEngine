// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "NiagaraActions.h"
#include "SNiagaraVersionWidget.h"



class SNiagaraEmitterVersionWidget : public SNiagaraVersionWidget
{
public:
	NIAGARAEDITOR_API void Construct(const FArguments& InArgs, UNiagaraEmitter* InEmitter, UNiagaraVersionMetaData* InMetadata, const FString& BasePackageName);

protected:
	NIAGARAEDITOR_API virtual FText GetInfoHeaderText() const override;
	NIAGARAEDITOR_API virtual void ExecuteSaveAsAssetAction(FNiagaraAssetVersion AssetVersion) override;
	virtual UObject* GetVersionedUObject() const override;
	virtual bool CanExposeAssetVersion(const FGuid& Version) const override;
	virtual bool CanDeleteAssetVersion(const FGuid& Version) const override;
	virtual bool EnableAssetVersioning() override;
	virtual FGuid AddAssetVersion(int32 Major, int32 Minor) override;
	virtual bool ExposeAssetVersion(const FGuid& Version) override;
	virtual bool DeleteAssetVersion(const FGuid& Version) override;

private:
	UNiagaraEmitter* Emitter = nullptr;
	FString BasePackageName;
};
