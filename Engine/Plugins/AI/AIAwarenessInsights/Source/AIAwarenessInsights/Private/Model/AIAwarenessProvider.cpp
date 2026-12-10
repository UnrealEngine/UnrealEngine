// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessProvider.h"

FAIAwarenessProvider::FAIAwarenessProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

FAIAwarenessTimeline& FAIAwarenessProvider::EditTimeline()
{
	Session.WriteAccessCheck();
	return Timeline;
}

const FAIAwarenessTimeline& FAIAwarenessProvider::GetTimeline() const
{
	Session.ReadAccessCheck();
	return Timeline;
}

FName GetAIAwarenessProviderName()
{
	static const FName Name(TEXT("AIAwarenessProvider"));
	return Name;
}

const FAIAwarenessProvider* ReadAIAwarenessProvider(const TraceServices::IAnalysisSession& InSession)
{
	return InSession.ReadProvider<FAIAwarenessProvider>(GetAIAwarenessProviderName());
}
