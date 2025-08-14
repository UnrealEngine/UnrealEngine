// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <HAL/Platform.h>

#if PLATFORM_WINDOWS

#include <StylusInputInterface.h>
#include <Containers/Array.h>
#include <Containers/Map.h>
#include <Templates/UniquePtr.h>

namespace UE::StylusInput::Private
{
	class FStylusInputImpl;
}

namespace UE::StylusInput::Private::RealTimeStylus
{
	class FRealTimeStylusInstance;

	class FRealTimeStylusInterface : public IStylusInputInterface
	{
	public:
		virtual FName GetName() override;

		virtual IStylusInputInstance* CreateInstance(SWindow& Window) override;
		virtual bool ReleaseInstance(IStylusInputInstance* Instance) override;

	private:
		friend FStylusInputImpl;

		static TUniquePtr<IStylusInputInterface> Create();

		struct FRefCountedInstance
		{
			TUniquePtr<FRealTimeStylusInstance> Instance;
			int32 RefCount;
		};

		TMap<SWindow*, FRefCountedInstance> Instances;
		uint32 NextInstanceID = 0;
	};
}

#endif
