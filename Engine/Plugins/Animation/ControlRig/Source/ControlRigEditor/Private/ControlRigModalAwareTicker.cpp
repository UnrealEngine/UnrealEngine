// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigModalAwareTicker.h"

#include "Application/SlateApplicationBase.h"
#include "Framework/Application/SlateApplication.h"

namespace UE::ControlRigEditor
{
	FControlRigModalAwareTicker::FControlRigModalAwareTicker(TFunction<bool(uint32 /*FrameNumber*/, float /*DeltaTime*/)> InPredicate)
		: Predicate(InPredicate)
		, Frame(GFrameNumber)
	{
		ModalTickerHandle = FSlateApplication::Get().GetOnModalLoopTickEvent().AddLambda(
			[this](float DeltaTime)
			{
				DoTick(DeltaTime);
			});

		CoreTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateLambda([this](float DeltaTime)
				{
					if (FSlateApplication::Get().GetActiveModalWindow().IsValid())
					{
						return true;
					}

					return DoTick(DeltaTime);
				})
		);
	}

	FControlRigModalAwareTicker::~FControlRigModalAwareTicker()
	{
		Unregister();
	}

	bool FControlRigModalAwareTicker::DoTick(float DeltaTime)
	{
		// Compensate for the fact that GFrameNumber doesn't increment when a modal window is open
		Frame = FMath::Max(Frame + 1, GFrameNumber);

		const bool bContinue = Predicate(Frame, DeltaTime);
		if (!bContinue)
		{
			Unregister();
		}

		return bContinue;
	}

	void FControlRigModalAwareTicker::Unregister()
	{
		if (ModalTickerHandle.IsValid() &&
			FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().GetOnModalLoopTickEvent().Remove(ModalTickerHandle);
			ModalTickerHandle.Reset();
		}

		if (CoreTickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(CoreTickerHandle);
			CoreTickerHandle.Reset();
		}
	}
}
