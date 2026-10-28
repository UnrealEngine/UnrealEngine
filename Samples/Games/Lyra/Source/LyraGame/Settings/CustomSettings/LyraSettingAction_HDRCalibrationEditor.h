// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameSettingAction.h"
#include "GameSettingValueDiscreteDynamic.h"
#include "GameSettingValueScalarDynamic.h"

#include "LyraSettingAction_HDRCalibrationEditor.generated.h"

class UGameSetting;

UCLASS()
class ULyraSettingAction_HDRCalibrationEditor : public UGameSettingAction
{
	GENERATED_BODY()
	
public:
	ULyraSettingAction_HDRCalibrationEditor();
	virtual TArray<UGameSetting*> GetChildSettings() override;

	/** Routes calibration changes through Apply/Cancel tracking. */
	void SetCalibrationUsedSetting(UGameSettingValueDiscreteDynamic_Bool* InSetting);
	UGameSettingValueDiscreteDynamic_Bool* GetCalibrationUsedSetting() const { return CalibrationUsedSetting.Get(); }

private:
	void HandleCalibrationSettingChanged(UGameSetting* InSetting, EGameSettingChangeReason InChangeReason);

	UPROPERTY()
	TObjectPtr<UGameSettingValueScalarDynamic> HDRCalibrationValueSetting;

	TWeakObjectPtr<UGameSettingValueDiscreteDynamic_Bool> CalibrationUsedSetting;
};
