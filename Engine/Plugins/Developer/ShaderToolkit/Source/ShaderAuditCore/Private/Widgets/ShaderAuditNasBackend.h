// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"
#include "Widgets/ShaderAuditBuildBackend.h"

namespace UE::ShaderAudit
{
	/** NAS source: flat NAS SHK scan on top of the shared local cache, with BuildRoot bytecode discovery when a group is expanded. */
	class FShaderAuditNasBackend final : public FShaderAuditBuildBackend
	{
	public:
		FShaderAuditNasBackend();
		virtual ~FShaderAuditNasBackend() override;

		virtual EShaderAuditBuildSource GetSource() const override
		{
			return EShaderAuditBuildSource::NAS;
		}

		/** Scans only the local cache; Refresh also scans the NAS. */
		virtual void Start() override
		{
			ScanLocalCache();
		}

		virtual void Refresh() override;
		virtual void Reset() override;
		virtual void Cancel() override;
		virtual bool IsBusy() const override;
		virtual bool AreRemoteRowsComplete() const override;
		virtual FText GetStatusText() const override;
		virtual TSharedPtr<SWidget> MakeSettingsWidget() override;

	protected:
		virtual FText GetSourceDisplayName() const override;

	private:
		void StopNasScan();

		FString NasDir;
		TSharedPtr<FNasScanProgress, ESPMode::ThreadSafe> NasScanProgress;
		FTSTicker::FDelegateHandle NasScanTickerHandle;
		/** Why the last NAS scan failed; empty after a successful or canceled scan. */
		FString NasScanError;
		bool bNasScanComplete = true;
		bool bScanCanceled = false;
	};
}
