// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceVDFrameInfoProcessor.h"

#include "Cadence/CadenceVisualDebugger.h"
#include "ChaosVDRecording.h"
#include "Misc/AssertionMacros.h"
#include "Templates/SharedPointer.h"
#include "Trace/ChaosVDTraceProvider.h"

FCadenceVDFrameInfoProcessor::FCadenceVDFrameInfoProcessor()
	: FChaosVDDataProcessorBase(FCadenceVDFrameInfo::WrapperTypeName)
{
}

bool FCadenceVDFrameInfoProcessor::ProcessRawData(const TArray<uint8>& InData)
{
	FChaosVDDataProcessorBase::ProcessRawData(InData);

	const TSharedPtr<FChaosVDTraceProvider> Provider = TraceProvider.Pin();
	if (!ensure(Provider.IsValid()))
	{
		return false;
	}

	FCadenceVDFrameInfo FrameInfo;
	if (!Chaos::VisualDebugger::ReadDataFromBuffer(InData, FrameInfo, Provider.ToSharedRef()))
	{
		return false;
	}

	/** The analyzer files frames under remapped ids, which differ from the traced ones when several recordings are loaded together. */
	FrameInfo.SolverID = Provider->GetRemappedSolverID(FrameInfo.SolverID);

	/** No current frame when the recording began inside this frame, whose start CVD never saw; the info is read and dropped with it. */
	if (FChaosVDSolverFrameData* SolverFrame = Provider->GetCurrentSolverFrame(FrameInfo.SolverID))
	{
		if (const TSharedPtr<FCadenceVDFrameInfo> FrameCustomData = SolverFrame->GetCustomData().GetOrAddDefaultData<FCadenceVDFrameInfo>())
		{
			*FrameCustomData = FrameInfo;
		}
	}
	return true;
}
