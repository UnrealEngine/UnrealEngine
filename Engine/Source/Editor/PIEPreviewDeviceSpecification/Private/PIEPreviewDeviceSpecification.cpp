// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PIEPreviewDeviceSpecification.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PIEPreviewDeviceSpecification)

class FPIEPreviewDeviceSpecificationModule
	: public IModuleInterface
{
public:

	// IModuleInterface interface

	virtual void StartupModule() override { }
	virtual void ShutdownModule() override { }
};


IMPLEMENT_MODULE(FPIEPreviewDeviceSpecificationModule, PIEPreviewDeviceSpecification);

UPIEPreviewDeviceSpecification::UPIEPreviewDeviceSpecification(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void PIEPreviewDeviceGeometry::NormalizeCutoutRects(TArray<FPIEPreviewDeviceCutout>& InOutCutouts, float DisplayWidth, float DisplayHeight)
{
	for (FPIEPreviewDeviceCutout& Cutout : InOutCutouts)
	{
		const float EdgeEpsilon = 2.0f;
		const bool bLeftFlush = Cutout.Left <= EdgeEpsilon;
		const bool bTopFlush = Cutout.Top <= EdgeEpsilon;
		const bool bRightFlush = Cutout.Right >= DisplayWidth - EdgeEpsilon;
		const bool bBottomFlush = Cutout.Bottom >= DisplayHeight - EdgeEpsilon;
		const int32 NumFlush = (bLeftFlush ? 1 : 0) + (bTopFlush ? 1 : 0) + (bRightFlush ? 1 : 0) + (bBottomFlush ? 1 : 0);
		const float Width = Cutout.Right - Cutout.Left;
		const float Height = Cutout.Bottom - Cutout.Top;

		// Devices report cutouts as bounding rects stretched to the display edge.
		// Chop the stretched part off by squaring the rect against its inner side, so it draws as the physical circle.
		if (NumFlush == 1 && bTopFlush && Height > Width)
		{
			Cutout.Top = Cutout.Bottom - Width;
		}
		else if (NumFlush == 1 && bBottomFlush && Height > Width)
		{
			Cutout.Bottom = Cutout.Top + Width;
		}
		else if (NumFlush == 1 && bLeftFlush && Width > Height)
		{
			Cutout.Left = Cutout.Right - Height;
		}
		else if (NumFlush == 1 && bRightFlush && Width > Height)
		{
			Cutout.Right = Cutout.Left + Height;
		}
		else
		{
			const float EdgeGap = 0.25f * FMath::Max(0.0f, FMath::Min(Width, Height));
			if (bLeftFlush)
			{
				Cutout.Left += EdgeGap;
			}
			if (bTopFlush)
			{
				Cutout.Top += EdgeGap;
			}
			if (bRightFlush)
			{
				Cutout.Right -= EdgeGap;
			}
			if (bBottomFlush)
			{
				Cutout.Bottom -= EdgeGap;
			}
		}
	}
}
