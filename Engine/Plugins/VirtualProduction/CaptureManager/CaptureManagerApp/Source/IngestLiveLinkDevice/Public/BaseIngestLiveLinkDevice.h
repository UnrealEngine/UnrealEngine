// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"

#include "Async/TaskProgress.h"
#include "Misc/Optional.h"

#include "BaseIngestLiveLinkDevice.generated.h"

/**
 * Base class that provides default implementations of core ingest capability functions.
 */
UCLASS(Abstract)
class INGESTLIVELINKDEVICE_API UBaseIngestLiveLinkDevice : public ULiveLinkDevice
	, public ILiveLinkDeviceCapability_Ingest
{
	GENERATED_BODY()

public:

	/**
	 * Function provides the Device Guid defined by the LiveLink Device Subsystem during device
	 * @returns Device unique ID
	 */
	FGuid GetDeviceGuid() const;

	//~ Begin ULiveLinkDevice interface

	/**
	 * Inherited function from the ULiveLinkDevice that is called when device is added
	 * @note Users are required to invoke this function if it is inherited in the users code.
	 * @params DeviceGuid Device unique ID
	 * @params Settigns Device settings
	 */
	virtual void OnDeviceAdded(const FGuid InDeviceGuid, ULiveLinkDeviceSettings* InSettings) override;

	/**
	 * Inherited function from the ULiveLinkDevice that is called when device is removed
	 * @note Users are required to invoke this function if it is inherited in the users code.
	 */
	virtual void OnDeviceRemoved() override;

	//~ End ULiveLinkDevice interface

protected:

	/**
	 * Function implements the default behaviour for conversion and upload to the UE of the take data
	 * @params TakeId Take identifier
	 * @params IngestOptions Ingest options used for conversion process
	 * @params TaskProgress Helper class that accumulates progress and reports the progress to the user
	 */
	void IngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions, TSharedPtr<UE::CaptureManager::FTaskProgress> InTaskProgress);

	/**
	 * Pure virtual function that returns the full path to the take data. Full path to the take data is required for the conversion step.
	 * @params TakeId Take identifier
	 * @returns Full path to the take data
	 */
	virtual FString GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const PURE_VIRTUAL(UBaseIngestLiveLinkDevice::GetFullTakePath, return FString(););

	//~ Begin ULiveLinkDeviceCapability_Ingest interface

	/**
	 * Inherited function from the ILiveLinkDeviceCapability_Ingest. The function is required to be implemented.
	 * @note In it's implementation, user may choose to call IngestTake function or to implement custom conversion and upload step
	 * @params TakeId Take identifier
	 * @params IngestOptions Ingest options used for conversion process
	 */
	virtual void RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions) override PURE_VIRTUAL(UBaseIngestLiveLinkDevice::RunIngestTake);

	/**
	 * Inherited function from the ILiveLinkDeviceCapability_Ingest. The function is required to be implemented.
	 * @note In it's default implementation, it will abort the default ingest process.
	 * @params TakeId Take identifier
	 */
	virtual void CancelIngest(int32 InTakeId) override;
	//~ End ULiveLinkDeviceCapability_Ingest interface

private:

	class FImpl;
	TPimplPtr<FImpl> Impl;

	FGuid DeviceGuid;
};
