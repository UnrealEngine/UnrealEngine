// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/StylizationTypes.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Stylization/StylizationTypesPrivate.h"

namespace UE::TextureSynthesis::Stylization
{
bool FRDGImage::IsValid() const
{
	return Buffer != nullptr && Size.X > 0 && Size.Y > 0;
}

bool FRDGScalarImage::IsValid() const
{
	return Buffer != nullptr && Size.X > 0 && Size.Y > 0;
}

FRDGScalarImage UploadScalarImage(FRDGBuilder& GraphBuilder, TConstArrayView<float> Values, FIntPoint Size, const TCHAR* Name)
{
	check(Values.Num() == static_cast<int64>(Size.X) * Size.Y);
	FRDGScalarImage Result;
	Result.Buffer = CreateStructuredBuffer(GraphBuilder, Name, sizeof(float), Values.Num(), Values.GetData(), Values.Num() * sizeof(float), ERDGInitialDataFlags::NoCopy);
	Result.Size = Size;
	return Result;
}

FRDGImage CreateImage(FRDGBuilder& GraphBuilder, FIntPoint Size, EImageValues Values, const TCHAR* Name)
{
	FRDGImage Result;
	Result.Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), Size.X * Size.Y), Name);
	Result.Size = Size;
	Result.Values = Values;
	return Result;
}

FIntVector TexelGroupCount(FIntPoint Size)
{
	return FComputeShaderUtils::GetGroupCount(Size, StylizationThreadGroupSize);
}
}
