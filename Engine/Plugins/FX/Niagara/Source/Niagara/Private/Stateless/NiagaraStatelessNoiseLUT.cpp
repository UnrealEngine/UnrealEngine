// Copyright Epic Games, Inc. All Rights Reserved.

#include "Stateless/NiagaraStatelessNoiseLUT.h"
#include "NiagaraSimplexNoise.h"

namespace NiagaraStateless
{
	static TGlobalResource<NiagaraStateless::FNoiseLUT> GGlobalLUT(32, 32, 0.1f);

	FNoiseLUT::FNoiseLUT(uint32 Rows, uint32 RowWidth, float FieldTravelSpeed)
		: LUTRows(Rows)
		, LUTRowWidth(RowWidth)
	{
		CpuData.AddUninitialized(LUTRows * LUTRowWidth);
		for (uint32 Row = 0; Row < LUTRows; ++Row)
		{
			FVector3f Position = FVector3f(Row * 1024.0f, Row * 511.0f, Row * 30.1f);
			FVector3f Sum = FVector3f::ZeroVector;

			uint32 RowOutputOffset = Row * LUTRowWidth;
			CpuData[RowOutputOffset++] = Sum;
			for (uint32 Column = 1; Column < LUTRowWidth; ++Column)
			{
				const FNiagaraMatrix3x4 J = JacobianSimplex_ALU(Position);
				const FVector3f Dir = FVector3f(J[1][2] - J[2][1], J[2][0] - J[0][2], J[0][1] - J[1][0]).GetSafeNormal();

				Sum += Dir * float(1.0f / float(LUTRowWidth));
				Position += Dir * FieldTravelSpeed;
				CpuData[RowOutputOffset++] = Sum;
			}
		}
	}

	void FNoiseLUT::InitRHI(FRHICommandListBase& RHICmdList)
	{
		const uint32 BufferByteSize = CpuData.Num() * CpuData.GetTypeSize();
		GpuData.Initialize(RHICmdList, TEXT("NiagaraStateless::FNoiseLUT"), BufferByteSize, EBufferUsageFlags::Static);

		void* UploadMemory = RHICmdList.LockBuffer(GpuData.Buffer, 0, BufferByteSize, RLM_WriteOnly);
		FMemory::Memcpy(UploadMemory, CpuData.GetData(), BufferByteSize);
		RHICmdList.UnlockBuffer(GpuData.Buffer);
	}

	void FNoiseLUT::ReleaseRHI()
	{
		GpuData.Release();
	}

	const FNoiseLUT& FNoiseLUT::GetGlobalLUT()
	{
		return GGlobalLUT;
	}
}
