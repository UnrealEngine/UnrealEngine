// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stateless/NiagaraStatelessCommon.h"
#include "RenderResource.h"
#include "RHIUtilities.h"

namespace NiagaraStateless
{
	class FNoiseLUT : public FRenderResource
	{
	public:
		explicit FNoiseLUT(uint32 Rows, uint32 RowWidth, float FieldTravelSpeed);

		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
		virtual void ReleaseRHI() override;

		uint32 GetNumRows() const { return LUTRows; }
		uint32 GetRowWidth() const { return LUTRowWidth; }
		TConstArrayView<FVector3f> GetCpuData() const { return CpuData; }
		FRHIShaderResourceView* GetGpuData() const { return GpuData.SRV; }

		static const FNoiseLUT& GetGlobalLUT();

	private:
		uint32				LUTRows = 0;
		uint32				LUTRowWidth = 0;

		TArray<FVector3f>	CpuData;
		FByteAddressBuffer	GpuData;
	};
}
